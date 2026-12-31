# 광선 추적 (Vulkan, GFX-9)

그리기는 OpenGL이 하고 **광선 추적만 Vulkan**(`VK_KHR_ray_query` 컴퓨트)이 합니다. 두 API가 텍스처와 세마포어를 공유합니다.

## 지금 되는 것 (GFX-9)
- `vulkan-1.dll`은 실행할 때 읽습니다. 링크 의존성이 없고, DLL·드라이버·광선 질의가 없으면 꺼진 채로 지금처럼 동작합니다.
- OpenGL이 도는 바로 그 GPU(`GL_DEVICE_UUID_EXT`)의 Vulkan 장치만 씁니다.
- 공유 텍스처(RGBA16F)와 세마포어 2개. CPU는 기다리지 않고 GPU가 순서를 지킵니다.
- 가속 구조: 메시마다 아래층 하나(처음 한 번, 압축), 위층은 `SetScene`마다 다시 만듭니다. `RT/RtDraws.h`가 렌더러의 그리기 목록을 그대로 넘깁니다.
- 맞은 곳: 거리·삼각형·앞뒤, 부드러운 법선, 알베도·발광·거칠기·금속(텍스처는 평균색), 알파 마스크는 구멍을 통과합니다(최대 128×128).
- 스킨 메시는 OpenGL의 스키닝 결과를 공유 버퍼로 받아 구조를 갱신합니다(GFX-12).
- 아직 빠진 것: 반투명, 노멀 맵, 재질 그래프, GPU에만 있는 메시. 렌더링에서 쓰는 것은 화면 밖 반사([ray-reflections](ray-reflections.md), 기본 꺼짐)뿐입니다.
- 웹 빌드에는 Vulkan 코드가 들어가지 않습니다.

## 비용 (Bistro, 물체 1,591개, RTX 5070 Ti Laptop)
| | |
|---|---|
| 첫 프레임(아래층 1,591개 만들기) | 약 2초 끊김, 65MB |
| 매 프레임 CPU (목록 변환, 위층 제출, 교환) | 0.6~0.7ms |
| 위층 만들기 GPU | 0.155ms |
| 위층 + 1920×1080 교환 (OpenGL이 기다린 시간) | 0.9~1.2ms (시험 무늬 쓰기 포함) |
| 8×8 교환만 | 0.5ms |

`BDG_RTX_SCENE=1`로 다시 잽니다. 드라이버가 명령을 프레임 끝까지 모아 두면 OpenGL이 결과를 몇 ms 늦게 받습니다. 효과를 넣을 때는 교환 직후 내보내야(flush) 합니다.

## 화면 밖 반사 (GFX-10)
`shaders/reflect.comp`가 CPU 공급원(`Render3D/RtReflect`)과 같은 광선을 같은 식(해·그림자, 지역 조명 최대 64개, GI 프로브)으로 밝혀 반쪽 크기 공유 텍스처에 씁니다. 교환 직후 양쪽에서 flush합니다. 장면은 한 프레임에 약 4ms어치씩 짓고, 아직 안 지어진 메시는 그동안 광선에 안 보입니다. 비용은 [ray-reflections](ray-reflections.md#비용).

## 셰이더
`Engine/RT/shaders/*.comp`를 고치면 `python tools/make_spirv.py`로 SPIR-V 헤더를 다시 만들어 함께 커밋합니다(개발할 때만 glslang이 필요, `BDG_GLSLANG`). `--check`는 컴파일러 없이 헤더가 소스와 맞는지 봅니다.

## 검사
`BDG_RTX_TEST=1`(`ui` 그룹): 1000회 교환의 픽셀 일치, 여러 크기, 장치를 잃은 뒤, 다시 켜기, CPU 추적(`RayScene`)과 광선 80,000개 비교(거리·삼각형·앞뒤·법선·재질), 마스크의 구멍. 지원하지 않는 컴퓨터는 `unsupported`로 통과합니다. `BDG_NO_VULKAN=1`은 끄고, `BDG_VK_VALIDATE=1`은 Khronos 검증 계층(설치돼 있을 때)을 켭니다.
