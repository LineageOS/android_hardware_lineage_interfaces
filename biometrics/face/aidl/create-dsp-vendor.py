#!/usr/bin/env python3
#
# SPDX-FileCopyrightText: 2026 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

"""Creates vendor/qcom/faceunlock-dsp, which lets the face HAL use Qualcomm's compute DSP.

Downloads the libraries and the model converter from Qualcomm's SDK and converts the models.
Has to run once, and again if the build reports that the models are outdated. Needs about
4 GB of disk space meanwhile.
"""

import argparse
import concurrent.futures
import hashlib
import http.client
import io
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.request
import venv
import zipfile
import zlib

HERE = pathlib.Path(__file__).resolve().parent
TOP = HERE.parents[5]

SDK_VERSION = "2.53.0.261127"
SDK_URL = (
    "https://softwarecenter.qualcomm.com/api/download/software/sdks/"
    f"Qualcomm_AI_Runtime_Community/All/{SDK_VERSION}/v{SDK_VERSION}.zip"
)

# Only chips that support 16 bit float.
# Name: QNN_SOC_MODEL in the SDK, version of the DSP
CHIPS = {
    "sm8450": (36, 69),
    "sm8475": (42, 69),
    "sm8550": (43, 73),
    "sm8650": (57, 75),
    "sm8750": (69, 79),
    "sm8850": (87, 81),
}

# The converter can't read most TFLite files. SFace can't be converted back to ONNX either, as its
# weights are stored as int8, so this is the original.
SFACE_URL = (
    "https://github.com/opencv/opencv_zoo/raw/main/models/face_recognition_sface/"
    "face_recognition_sface_2021dec.onnx"
)
SFACE_SHA256 = "0ba9fbfa01b5270c96627c4ef784da859931e02f04419c829e83484087c34e79"
MODELS = {
    "blazeface": [],
    "face_landmarks": ["--source_model_input_shape", "input_12", "1,256,256,3"],
    "minifasnet_v1se": [],
    "minifasnet_v2": [],
    "sface": ["--source_model_input_layout", "data", "NCHW",
              "--desired_input_layout", "data", "NHWC"],
}

# The versions of this day, other than the ones that the SDK and TensorFlow agree on
PACKAGES_DATE = "2026-12-31"
PACKAGES = (
    "absl-py aenum attrs dash decorator jinja2 lxml mako matplotlib numpy==1.26.4 onnx==1.17.0 "
    "onnxruntime opencv-python-headless packaging pandas psutil pydantic pytest pyyaml requests "
    "rich scipy six tensorflow-cpu==2.19.1"
).split()

ANDROID_BP = """\
//
// SPDX-FileCopyrightText: 2026 The LineageOS Project
// SPDX-License-Identifier: Apache-2.0
//

// Created by create-dsp-vendor.py of the face HAL

soong_namespace {
}

cc_defaults {
    name: "faceunlock_dsp_library",
    vendor: true,
    compile_multilib: "64",
    relative_install_path: "faceunlock",
    check_elf_files: false,
    strip: {
        none: true,
    },
}
%(libraries)s
filegroup {
    name: "faceunlock_dsp_model",
    srcs: select(soong_config_variable("faceunlock", "dsp_soc"), {
%(models)s
    }),
}

// Fails if the models of the HAL have changed since they were converted
genrule {
    name: "faceunlock_dsp_checked",
    srcs: [
        "models/sources",
        ":faceunlock_dsp_model",
        ":faceunlock_models",
    ],
    out: ["dsp.bin"],
    cmd: "for f in $(locations :faceunlock_models); do " +
        "echo $$(sha256sum < $$f | cut -c1-64) $$(basename $$f); done | sort -k2 | " +
        "diff $(location models/sources) - || " +
        "{ echo 'The converted models are outdated, run create-dsp-vendor.py' >&2; exit 1; }; " +
        "cp $(location :faceunlock_dsp_model) $(out)",
}

prebuilt_etc {
    name: "faceunlock_dsp.bin",
    vendor: true,
    relative_install_path: "faceunlock",
    filename: "dsp.bin",
    src: ":faceunlock_dsp_checked",
}
"""

LIBRARY_BP = """
cc_prebuilt_library_shared {
    name: "faceunlock_%(name)s",
    defaults: ["faceunlock_dsp_library"],
    stem: "%(name)s",
    srcs: ["lib/%(name)s.so"],
}
"""

DSP_MK = """\
#
# SPDX-FileCopyrightText: 2026 The LineageOS Project
# SPDX-License-Identifier: Apache-2.0
#

# Created by create-dsp-vendor.py of the face HAL

# Set FACEUNLOCK_DSP_SOC to one of these chips before inheriting this.
%(chips)s

FACEUNLOCK_DSP_VERSION := $(FACEUNLOCK_DSP_VERSION_$(FACEUNLOCK_DSP_SOC))
ifeq ($(FACEUNLOCK_DSP_VERSION),)
$(error FACEUNLOCK_DSP_SOC "$(FACEUNLOCK_DSP_SOC)" is not supported)
endif

PRODUCT_SOONG_NAMESPACES += \\
    vendor/qcom/faceunlock-dsp

PRODUCT_PACKAGES += \\
    faceunlock_dsp.bin \\
    faceunlock_libQnnHtp \\
    faceunlock_libQnnHtp$(FACEUNLOCK_DSP_VERSION)Skel \\
    faceunlock_libQnnHtp$(FACEUNLOCK_DSP_VERSION)Stub \\
    faceunlock_libQnnSystem

$(call soong_config_set,faceunlock,dsp_soc,$(FACEUNLOCK_DSP_SOC))
"""


def fetch(url, first=None, last=None):
    headers = {"User-Agent": "create-dsp-vendor"}
    if first is not None:
        headers["Range"] = f"bytes={first}-{last}"
    for attempt in range(7):
        try:
            request = urllib.request.Request(url, headers=headers)
            with urllib.request.urlopen(request, timeout=60) as response:
                if first is not None and response.status != 206:
                    sys.exit("The server doesn't support partial downloads anymore")
                data = response.read()
            if first is None or len(data) == last - first + 1:
                return data
            error = "incomplete"
        except (OSError, http.client.HTTPException) as exception:
            error = exception
        # The server fails now and then
        time.sleep(2**attempt)
    sys.exit(f"Failed to download {url}: {error}")


class RemoteFile(io.RawIOBase):
    """For the index of the SDK, which is at the end of the archive."""

    def __init__(self, url):
        # The server refuses HEAD
        request = urllib.request.Request(url, headers={"User-Agent": "create-dsp-vendor",
                                                       "Range": "bytes=0-0"})
        with urllib.request.urlopen(request, timeout=60) as response:
            self.size = int(response.headers["Content-Range"].rpartition("/")[2])
        self.url = url
        self.position = 0

    def readable(self):
        return True

    def seekable(self):
        return True

    def tell(self):
        return self.position

    def seek(self, offset, whence=os.SEEK_SET):
        self.position = offset + (0, self.position, self.size)[whence]
        return self.position

    def readinto(self, buffer):
        end = min(self.size, self.position + len(buffer))
        if end <= self.position:
            return 0
        data = fetch(self.url, self.position, end - 1)
        buffer[: len(data)] = data
        self.position = end
        return len(data)


def download_sdk(target, wanted):
    """Extracts the wanted files without downloading the others."""
    remote = RemoteFile(SDK_URL)
    archive = zipfile.ZipFile(io.BufferedReader(remote, 1 << 20))
    entries = sorted(archive.infolist(), key=lambda entry: entry.header_offset)
    ends = [entry.header_offset for entry in entries[1:]] + [archive.start_dir]
    prefix = f"qairt/{SDK_VERSION}/"

    # Neighbors are downloaded together, up to a limit
    groups = []
    for entry, end in zip(entries, ends):
        name = entry.filename.removeprefix(prefix)
        if entry.is_dir() or not wanted(name):
            continue
        if groups and groups[-1][-1][2] == entry.header_offset and \
                end - groups[-1][0][1].header_offset < 32 << 20:
            groups[-1].append((name, entry, end))
        else:
            groups.append([(name, entry, end)])
    size = sum(group[-1][2] - group[0][1].header_offset for group in groups)
    if size > 1e6:
        print(f"Downloading {size / 1e6:.0f} MB of the SDK", flush=True)

    def extract(group):
        start = group[0][1].header_offset
        data = fetch(SDK_URL, start, group[-1][2] - 1)
        for name, entry, _ in group:
            header = entry.header_offset - start
            name_size, extra_size = struct.unpack_from("<HH", data, header + 26)
            begin = header + 30 + name_size + extra_size
            content = data[begin : begin + entry.compress_size]
            if entry.compress_type == zipfile.ZIP_DEFLATED:
                content = zlib.decompress(content, -zlib.MAX_WBITS)
            path = (target / name).resolve()
            if zlib.crc32(content) != entry.CRC or not path.is_relative_to(target.resolve()):
                sys.exit(f"{name} is broken")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(content)
            if name.startswith("bin/"):
                path.chmod(0o755)

    with concurrent.futures.ThreadPoolExecutor(4) as executor:
        list(executor.map(extract, groups))


def run(log, command, **kwargs):
    with open(log, "w") as output:
        result = subprocess.run([str(part) for part in command], stdout=output, stderr=output,
                                check=False, **kwargs)
    if result.returncode:
        lines = pathlib.Path(log).read_text(errors="replace").splitlines()
        sys.exit("\n".join(lines[-15:]) + f"\n{command[0]} failed")


def create_python(work):
    """The converter needs Python 3.12."""
    print("Installing Python packages", flush=True)
    venv.create(work / "uv", with_pip=True)
    run(work / "uv.log", [work / "uv/bin/pip", "install", "uv"])
    env = os.environ | {"UV_PYTHON_INSTALL_DIR": str(work / "python"),
                        "UV_CACHE_DIR": str(work / "cache")}
    uv = work / "uv/bin/uv"
    run(work / "python.log", [uv, "venv", "--managed-python", "--python", "3.12", work / "venv"],
        env=env)
    install = [uv, "pip", "install", "--python", work / "venv", "--exclude-newer", PACKAGES_DATE]
    run(work / "packages.log", install + PACKAGES, env=env)
    # Asks for an older protobuf than it needs
    run(work / "tf2onnx.log", install + ["--no-deps", "tf2onnx==1.16.1"], env=env)
    return work / "venv/bin/python"


def sdk_environment(work, sdk):
    clang = sorted((TOP / "prebuilts/clang/host/linux-x86").glob(
        "clang-r*/lib/x86_64-unknown-linux-gnu/libc++.so.1"))
    if not clang:
        sys.exit("No clang in prebuilts/clang/host/linux-x86")
    libraries = work / "libc++"
    libraries.mkdir()
    for name in ("libc++", "libc++abi", "libunwind"):
        source = clang[-1].parent / f"{name}.so.1"
        if not source.exists():
            source = source.with_suffix("")
        (libraries / f"{name}.so.1").symlink_to(source)
    python = next((work / "python").glob("*/lib/libpython3.12.so.1.0")).parent
    return os.environ | {
        "QNN_SDK_ROOT": str(sdk),
        "PYTHONPATH": str(sdk / "lib/python"),
        "LD_LIBRARY_PATH": f"{sdk / 'lib/x86_64-linux-clang'}:{libraries}:{python}",
    }


def convert_model(work, python, sdk, env, name):
    onnx = work / f"{name}.onnx"
    if name == "sface":
        data = fetch(SFACE_URL)
        if hashlib.sha256(data).hexdigest() != SFACE_SHA256:
            sys.exit("SFace has changed")
        onnx.write_bytes(data)
    else:
        run(work / f"{name}.onnx.log",
            [python, "-m", "tf2onnx.convert", "--opset", "13",
             "--tflite", HERE / f"models/{name}.tflite", "--output", onnx])
    # The name of the file becomes the name of the model
    run(work / f"{name}.log",
        [python, sdk / "bin/x86_64-linux-clang/qairt-converter", "--input_network", onnx,
         "--output_path", work / f"{name}.dlc", *MODELS[name]], env=env)


def build_chip(work, sdk, env, chip):
    soc, version = CHIPS[chip]
    libraries = sdk / "lib/x86_64-linux-clang"
    options = work / f"{chip}.json"
    # 0 is all of the fast memory that the chip has
    options.write_text(json.dumps({
        "graphs": [{"graph_names": list(MODELS), "vtcm_mb": 0, "O": 3}],
        "devices": [{"soc_model": soc, "dsp_arch": f"v{version}", "pd_session": "unsigned"}],
    }))
    config = work / f"{chip}.config.json"
    config.write_text(json.dumps({"backend_extensions": {
        "shared_library_path": str(libraries / "libQnnHtpNetRunExtensions.so"),
        "config_file_path": str(options),
    }}))
    run(work / f"{chip}.log",
        [sdk / "bin/x86_64-linux-clang/qnn-context-binary-generator",
         "--backend", libraries / "libQnnHtp.so", "--model", libraries / "libQnnModelDlc.so",
         "--dlc_path", ",".join(str(work / f"{name}.dlc") for name in MODELS),
         "--binary_file", chip, "--output_dir", work / "chips", "--config_file", config,
         "--log_level", "error"], env=env)


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--output", type=pathlib.Path, default=TOP / "vendor/qcom/faceunlock-dsp")
    parser.add_argument("--accept-license", action="store_true",
                        help="don't ask about the license of the SDK")
    args = parser.parse_args()

    versions = sorted({version for _, version in CHIPS.values()})
    # Name in the output: folder in the SDK
    libraries = {"libQnnHtp": "aarch64-android", "libQnnSystem": "aarch64-android"}
    for version in versions:
        libraries[f"libQnnHtpV{version}Skel"] = f"hexagon-v{version}/unsigned"
        libraries[f"libQnnHtpV{version}Stub"] = "aarch64-android"
    files = {f"lib/{folder}/{name}.so" for name, folder in libraries.items()}
    documents = {"LICENSE.pdf", "QNN_NOTICE.txt"}
    tools = ("bin/x86_64-linux-clang/", "lib/x86_64-linux-clang/", "lib/python/")

    with tempfile.TemporaryDirectory(prefix="faceunlock-dsp-", dir=os.environ.get("TMPDIR")) as tmp:
        work = pathlib.Path(tmp)
        sdk = work / "sdk"
        download_sdk(sdk, lambda name: name in documents)
        if not args.accept_license:
            print(f"The libraries belong to Qualcomm, see {sdk / 'LICENSE.pdf'}\n"
                  "It doesn't allow to distribute them on their own and advises against using them "
                  "for\nbiometric identification.")
            if input("Do you accept the license? [y/N] ").strip().lower() != "y":
                sys.exit(1)

        with concurrent.futures.ThreadPoolExecutor() as executor:
            download = executor.submit(
                download_sdk, sdk, lambda name: name in files or name.startswith(tools))
            python = executor.submit(create_python, work).result()
            download.result()
            env = sdk_environment(work, sdk)
            print("Converting the models", flush=True)
            list(executor.map(lambda name: convert_model(work, python, sdk, env, name), MODELS))
            list(executor.map(lambda chip: build_chip(work, sdk, env, chip), CHIPS))

        output = args.output
        for folder in ("lib", "models"):
            shutil.rmtree(output / folder, ignore_errors=True)
            (output / folder).mkdir(parents=True)
        for name, folder in libraries.items():
            shutil.copy(sdk / f"lib/{folder}/{name}.so", output / f"lib/{name}.so")
        for name in documents:
            shutil.copy(sdk / name, output / name)
        for chip in CHIPS:
            shutil.copy(work / f"chips/{chip}.bin", output / f"models/{chip}.bin")
        (output / "models/sources").write_text("".join(
            f"{hashlib.sha256(path.read_bytes()).hexdigest()} {path.name}\n"
            for path in sorted((HERE / "models").glob("*.tflite"))))
        first, *others = CHIPS
        (output / "Android.bp").write_text(ANDROID_BP % {
            "libraries": "".join(LIBRARY_BP % {"name": name} for name in sorted(libraries)),
            "models": "\n".join(
                [f'        "{chip}": ["models/{chip}.bin"],' for chip in others]
                + [f'        default: ["models/{first}.bin"],']),
        })
        (output / "dsp.mk").write_text(DSP_MK % {"chips": "\n".join(
            f"FACEUNLOCK_DSP_VERSION_{chip} := V{version}"
            for chip, (_, version) in CHIPS.items())})
    print(f"Created {output}")


if __name__ == "__main__":
    main()
