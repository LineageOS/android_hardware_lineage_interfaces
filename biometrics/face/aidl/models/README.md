# Face unlock models

| File | Source | License |
|---|---|---|
| `blazeface.tflite` | MediaPipe `blaze_face_short_range.tflite` (float16) | Apache-2.0 |
| `sface.tflite` | opencv_zoo `face_recognition_sface_2021dec.onnx` | Apache-2.0 |
| `minifasnet_v2.tflite` | minivision-ai/Silent-Face-Anti-Spoofing `2.7_80x80_MiniFASNetV2.pth` | Apache-2.0 |
| `minifasnet_v1se.tflite` | minivision-ai/Silent-Face-Anti-Spoofing `4_0_0_80x80_MiniFASNetV1SE.pth` | Apache-2.0 |
| `face_landmarks.tflite` | `face_landmarks_detector.tflite` from MediaPipe `face_landmarker.task` (float16) | Apache-2.0 |

All but the unmodified MediaPipe models were converted to float32 TensorFlow Lite
with onnx2tf 2.6.9, without changing the weights.
The weights of SFace were then stored as int8 with ai-edge-quantizer 0.5.1,
as newer versions write files that the TensorFlow Lite in Android cannot read:

```python
q = quantizer.Quantizer("sface_float32.tflite", recipe.weight_only_wi8_afp32())
q.quantize().export_model("sface.tflite")
```
