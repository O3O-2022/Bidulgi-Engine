# 광선 추적 (Vulkan, GFX-9)

그리기는 OpenGL이 하고 **광선 추적만 Vulkan**(`VK_KHR_ray_query` 컴퓨트)이 합니다. 두 API가 텍스처와 세마포어를 공유합니다.

## 지금 되는 것 (1단계)
- `vulkan-1.dll`은 실행할 때 읽습니다. 링크 의존성이 없고, DLL·드라이버·광선 질의가 없으면 꺼진 채로 지금처럼 동작합니다.
- OpenGL이 도는 바로 그 GPU(`GL_DEVICE_UUID_EXT`)의 Vulkan 장치만 씁니다.
- 공유 텍스처(RGBA16F)와 세마포어 2개로 Vulkan이 쓴 것을 OpenGL이 읽습니다. CPU는 기다리지 않고 GPU가 순서를 지킵니다.
- 웹 빌드에는 Vulkan 코드가 들어가지 않습니다.

## 셰이더
`Engine/RT/shaders/*.comp`를 고치면 `python tools/make_spirv.py`로 SPIR-V 헤더를 다시 만들어 함께 커밋합니다(개발할 때만 glslang이 필요, `BDG_GLSLANG`). `--check`는 컴파일러 없이 헤더가 소스와 맞는지 봅니다.

## 검사
`BDG_RTX_TEST=1`(`ui` 그룹): 1000회 교환의 픽셀 일치, 여러 크기, 장치를 잃은 뒤, 다시 켜기. 지원하지 않는 컴퓨터는 `unsupported`로 통과합니다. `BDG_NO_VULKAN=1`은 끄고, `BDG_VK_VALIDATE=1`은 Khronos 검증 계층(설치돼 있을 때)을 켭니다.
