<div align="center">

<img src="docs-media/svg/hero.svg" width="100%" alt="Bidulgi Engine — 비둘기 엔진. AI와 사람이 같은 명령으로 만드는, 모든 데이터가 텍스트인 게임 엔진">

**C++20 게임 엔진 + 에디터** — 텍스트(JSONL) 데이터 · C# / Graph / Lua · `bdg` CLI · MCP 서버

[![CI](https://github.com/O3O-2022/Bidulgi-Engine/actions/workflows/ci.yml/badge.svg)](https://github.com/O3O-2022/Bidulgi-Engine/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-f59e32.svg)](LICENSE)
![Status](https://img.shields.io/badge/status-pre--alpha-5f6670.svg)
![C++20](https://img.shields.io/badge/C%2B%2B-20-4b8ee6.svg)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Web-72c04e.svg)
[![Discord](https://img.shields.io/badge/Discord-%EC%B0%B8%EC%97%AC%ED%95%98%EA%B8%B0-5865F2?logo=discord&logoColor=white)](https://discord.gg/fQasmAYw9D)

[1분 요약](#-1분-요약) · [빠른 시작](#-빠른-시작) · [작동 원리](#-작동-원리) · [기능](#-기능) · [bdg CLI와 AI](#-bdg-cli와-ai) · [로드맵](#-로드맵) · [문서](#-문서) · [커뮤니티](#-커뮤니티)

</div>

<img src="Docs/images/editor-main.jpg" width="100%" alt="비둘기 에디터: FPS 템플릿을 열고 상자를 고른 모습">

## 🐦 1분 요약

비둘기 엔진은 **씬, 프리팹, 그래프, UI를 모두 텍스트로 저장하는 게임 엔진과 에디터**입니다. 에디터에서 누른 버튼, 터미널의 `bdg`, AI 에이전트가 모두 같은 명령으로 장면을 고칩니다. 사용법은 유니티에, 도구 구성은 언리얼에 가깝습니다.

| | |
|---|---|
| **지금 됩니다** | 3D·2D 게임 만들기, C#·Graph·Lua 스크립트, 애니메이션·시퀀서·게임 UI, 물리·소리·파티클, 적 AI, 멀티플레이, **Windows exe와 웹(브라우저)으로 내보내기** |
| **아직 안 됩니다** | Android로 내보내기, C# 게임을 웹으로 내보내기, 여러 명이 함께 편집하기 |
| **실제 기기 확인 전** | 게임패드, 터치 기기, 노치가 있는 휴대폰. 게임 UI의 패드·터치 검사는 입력을 흉내 내서 했습니다 |
| **필요한 PC** | 에디터는 Windows. 그래픽은 OpenGL 4.5 |
| **라이선스** | 엔진은 MIT, 로열티 없음. 템플릿 코드는 0BSD, 템플릿 에셋은 CC0 |

> [!WARNING]
> **프리알파입니다.** API와 파일 형식이 아직 바뀝니다. 항목별 진행 상황은 [작업 대기열](Docs/QUEUE.md)에 있습니다.

## 🚀 빠른 시작

**1. 빌드합니다.** Windows, Visual Studio 2022(C++ 데스크톱), CMake 3.24 이상, Python 3, git이 필요합니다. 첫 구성 때 라이브러리를 내려받습니다. C# 스크립트에는 .NET 8 이상 SDK도 필요합니다(없으면 C#만 빠집니다).

```powershell
git clone https://github.com/O3O-2022/Bidulgi-Engine.git
cd Bidulgi-Engine
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

**2. 게임을 하나 만듭니다.** 에디터를 켜면 프로젝트 허브가 열립니다. **새 프로젝트**에서 템플릿을 고르고, 에디터가 열리면 **플레이**를 누르세요.

```powershell
.\Bin\BidulgiEditor.exe
```

명령줄로도 만들 수 있습니다. 만든 폴더는 허브의 **열기…** 로 엽니다.

```powershell
.\Bin\bdg.exe new MyGame --template fps
```

**3. 내보냅니다.** 결과는 `MyGame\Builds\` 아래에 생깁니다.

```powershell
.\Bin\bdg.exe build --project MyGame
```

<img src="Docs/images/hub-new-project.jpg" width="100%" alt="프로젝트 허브의 새 프로젝트 화면과 템플릿 9개">

| 템플릿 | 내용 |
|---|---|
| `empty` · `basic3d` · `basic2d` | 빈 장면, 3D와 2D의 출발점 |
| `fps` | 1인칭 사격장: 총, 표적, 점수, 메뉴 |
| `thirdperson` | 3인칭 캐릭터: 블렌드, 발 IK, 따라오는 카메라 |
| `platformer2d` | 도형으로 만든 Box2D 플랫포머 |
| `pixelhop` | 그림과 타일맵으로 만든 2D 게임(Lua). Windows와 웹 양쪽으로 나갑니다 |
| `arena` | 2~4명 멀티플레이 |
| `webrunner` | Lua로 만든 작은 게임. Windows와 웹 양쪽으로 나갑니다 |

처음이라면 [설치와 첫 프로젝트](Docs/guide/01-install.md)부터 [첫 게임 만들기](Docs/guide/03-first-game.md)까지 안내서를 따라가는 것이 가장 쉽습니다.

## 🧭 작동 원리

<img src="docs-media/svg/how-it-works.svg" width="100%" alt="에디터 UI, bdg CLI, AI 에이전트가 모두 같은 명령 버스를 거쳐 JSONL 씬을 고칩니다">

모든 편집은 **명령 버스** 하나를 지나갑니다. 그래서 누가 고쳤든 같은 방식으로 되돌리고, `--dry-run`으로 결과를 미리 봅니다. 장면은 **JSONL**(한 줄에 오브젝트 하나)이라 git에서 비교하고 병합할 수 있습니다. 게임을 내보낼 때는 묶음 파일(`.bpak`)로 바뀝니다.

## 🎬 기능

### 그래픽

| | |
|---|---|
| <img src="Docs/images/bistro-street.jpg" alt="Bistro 거리의 식당"> | <img src="Docs/images/bistro-tree.jpg" alt="Bistro 광장의 나무와 그림자"> |

<sub>장면: Amazon Lumberyard Bistro. 광선 추적은 끄고 찍었습니다.</sub>

OpenGL 4.5 포워드+ PBR 렌더러입니다. 품질은 최소부터 최고까지 5단계입니다. 2026년 12월에 여덟 가지를 더했습니다.

| 기능 | 내용 |
|---|---|
| [하늘과 구름](Docs/features/sky-and-clouds.md) | 시간 값 하나로 낮, 노을, 밤이 바뀌고 입체 구름이 땅에 그림자를 드리웁니다 |
| [물](Docs/features/water.md) | 파도, 반사와 굴절, 물가 거품, 물체가 뜨는 부력 |
| [재질 종류](Docs/features/materials-and-textures.md) | 클리어코트, 피부, 천, 이방성 |
| [입체 표면](Docs/features/materials-and-textures.md) | 높이 맵으로 실제로 파여 보이는 벽과 바닥 |
| [면 조명과 접촉 그림자](Docs/features/lights.md) | 사각형과 튜브 모양 조명 |
| [모션 블러](Docs/features/motion-blur.md) | 카메라와 물체. 게임 화면에만 적용되고 기본은 꺼짐 |
| [자동 LOD](Docs/features/lod.md)와 [가려진 물체 빼기](Docs/features/occlusion-culling.md) | 멀거나 가려진 것을 덜 그려 큰 장면이 빨라집니다 |
| [업스케일](Docs/features/upscaling.md) | 낮은 해상도로 그려 선명하게 키웁니다. 기본은 꺼짐 |

그 밖에 캐스케이드 그림자, SSAO, SSR, TAA, 볼류메트릭 포그, 포스트 프로세스 볼륨, 지형과 풀·나무가 있습니다. [전역 조명](Docs/features/global-illumination.md)은 라이트맵과 프로브로 동작합니다.

더 최근에 들어온 것도 있습니다.

- **[데칼](Docs/features/decals.md)**: 총알 자국이나 얼룩을 표면에 입힙니다. 스크립트 한 줄로 만들 수 있습니다.
- **[GPU 컬링](Docs/features/gpu-culling.md)**: 같은 물체가 아주 많은 장면에서 저절로 켜져, 그릴 물체를 GPU가 고릅니다.
- **광선 추적**: [해 그림자](Docs/features/ray-shadows.md), [반사](Docs/features/ray-reflections.md), [간접광](Docs/features/fine-indirect-light.md)을 광선으로 계산합니다. **기본은 꺼져 있고** Project Settings의 Display에서 켭니다. Vulkan 광선 추적이 되는 그래픽 카드가 필요하며, 안 되는 PC와 웹에서는 켜도 기존 방식으로 그립니다.

| | | |
|---|---|---|
| <img src="Docs/images/sky-clouds.jpg" alt="해질녘 하늘과 구름"> | <img src="Docs/images/water.jpg" alt="물가 거품과 물에 뜬 상자"> | <img src="Docs/images/materials.jpg" alt="클리어코트, 피부, 천, 이방성 공"> |
| 하늘과 구름 | 물 | 클리어코트, 피부, 천, 이방성 |

### 2D

이미지를 씬 뷰로 끌어다 놓으면 **스프라이트**가 됩니다. 앞뒤 순서, 뒤집기, 색, 픽셀 아트 설정이 있고, 스프라이트 시트를 칸으로 잘라 `SpriteAnimator`로 재생합니다. 원근 없는 **2D 카메라**와 씬 뷰의 2D 보기, Box2D 물리도 있습니다. **타일맵**은 씬 뷰에서 붓으로 칠하고, 막힌 칸의 충돌은 저절로 만들어집니다. [2D / 3D 통합](Docs/features/2d-3d.md)

<img src="Docs/images/sprites-2d.jpg" width="100%" alt="2D 보기에서 비둘기 스프라이트를 고른 모습">

### 게임 코드

C#, Graph, Lua가 같은 이름의 [쉬운 API](Docs/features/easy-api.md)를 씁니다. 세 가지 모두 고치면 다시 켜지 않고 반영됩니다. 성능이 필요한 곳에는 [C++ 모듈](Docs/features/native-modules.md)을 쓸 수 있습니다.

```csharp
// C#: FPS 템플릿의 표적을 줄인 것
using Bidulgi;

public class Target : Behaviour {
  [Edit, Range(1, 100)] int points = 1;
  [Auto] Rigidbody? body = null;

  public void Hit(Projectile bullet, Collision c) {
    body?.AddImpulse(c.normal * bullet.Impulse);
    Vfx.Play("Spark", c.point);
    ScoreKeeper.Add(points, gameObject.Name);
    Destroy(gameObject, after: 1.5f);
  }
}
```

```lua
-- Lua: UI 디자이너로 만든 버튼이 부르는 함수
local M = Behaviour { rebinding = "" }
function M.OnResume(self) UI.Close("PauseMenu") end
```

**Graph**는 노드를 잇는 비주얼 스크립팅입니다. 실행 중에 지나간 선과 실제 값이 보이고, 중단점을 걸고, 그래프를 문장으로 읽을 수 있습니다. [Graph 안내서](Docs/guide/05-graph.md)

<img src="Docs/images/graph-running.jpg" width="100%" alt="플레이 중인 그래프: 지나간 선과 실제 값">

### 애니메이션과 연출

- **애니메이션**: 관절 키 레이어, 몽타주, Notify와 Notify State, Anim Graph(상태 머신), IK, 래그돌, 표정을 만드는 [형상 키](Docs/features/animation.md)(glTF와 FBX의 블렌드 셰이프). [안내서](Docs/guide/04-animation.md)
- **시퀀서**: 물체, 카메라, 소리, 이벤트 트랙으로 컷신을 만듭니다. [안내서](Docs/guide/07-sequencer-spline.md)
- **스플라인**: 곡선을 따라 길을 깔고, 물체를 놓고, 움직입니다.

| | |
|---|---|
| <img src="Docs/images/animation-montage.jpg" alt="몽타주 타임라인의 Notify와 Notify State"> | <img src="Docs/images/anim-graph.jpg" alt="3인칭 템플릿의 Anim Graph"> |
| **몽타주**와 Notify State | **Anim Graph** |

<img src="Docs/images/sequencer.jpg" width="100%" alt="Sequencer 탭의 트랜스폼, 카메라 컷, 이벤트 트랙">

### 적 AI

- **[길찾기](Docs/features/navigation.md)**: 콜라이더와 지형에서 걸을 수 있는 바닥을 구하고, `NavAgent`가 서로 비켜 가며 걷습니다. 문처럼 움직이는 장애물도 됩니다.
- **[행동 트리](Docs/features/behavior-tree.md)**: 순찰, 추격, 공격 같은 행동을 `.btree` 텍스트 파일로 만들고 Graph 화면에서 편집합니다.
- **[감지](Docs/features/perception.md)**: 거리, 각도, 벽을 따지는 시야와 소리를 듣는 청각, 잊는 시간이 있습니다.

<img src="Docs/images/behavior-tree.jpg" width="100%" alt="플레이 중인 행동 트리: 실행 중인 가지에 테두리">

### 게임 UI

**UI 디자이너**에서 메뉴와 HUD를 배치하고 버튼을 스크립트에 잇습니다. [안내서](Docs/guide/06-ui-designer.md) · [위젯 설명](Docs/features/ui-widgets.md)

- **완성품 화면**: 타이틀, 일시 정지, 설정, 가방, 대화, 결과, 체력, 보스, 콤보를 끌어다 놓습니다.
- **스타일**: 깔끔함, 액션, 픽셀 세 가지가 들어 있고, `.uistyle` 파일로 직접 만들 수 있습니다.
- **목록**: 목록, 타일, 트리는 보이는 줄만 만들어서 항목이 많아도 가볍습니다.
- **노치 여백**: HUD를 화면의 안전 영역 안에 둡니다.
- **[OnGUI](Docs/features/on-gui.md)**: Lua나 C# 코드 몇 줄로 디버그 창과 버튼을 띄웁니다.

<img src="Docs/images/ui-designer.jpg" width="100%" alt="UI Designer에서 연 설정 메뉴">

### 게임 기능과 도구

- **게임 기능**: Jolt·Box2D 물리, 입력 액션, 파티클, 프리팹, 저장과 불러오기
- **[소리](Docs/features/audio.md)**: 3D 소리와 믹서 그룹. 벽 뒤 소리는 먹먹해지고, 방 크기에 따라 울림이 달라집니다
- **멀티플레이**: 서버가 정답을 갖는 복제, RPC, 이동 예측, 리슨·전용 서버. 에디터에서 최대 4명을 한꺼번에 띄워 시험합니다. [설명](Docs/features/multiplayer.md)
- **디버깅**: 콘솔, 디버그 그리기, 실행 중 상태와 조건 멈춤, 프로파일러. [안내서](Docs/guide/08-debugging.md)
- **패키지**: 폴더나 git 주소로 에셋과 스크립트를 나눠 씁니다. [안내서](Docs/guide/09-packages.md)
- **한글**: 에디터와 게임 UI에 한글이 나오고, 에디터에서 조합 중인 글자도 바로 보입니다.

### 웹으로 내보내기

Lua와 Graph로 만든 게임은 브라우저(WebGL2)에서 돕니다. **C#과 C++ 모듈은 웹에서 돌지 않으며**, 빌드가 해당 파일 이름을 알려 주고 멈춥니다. 볼류메트릭 포그와 광선 추적처럼 웹에서 꺼지는 그래픽 기능도 있습니다.

웹 플레이어를 한 번 빌드해 둬야 합니다. Emscripten SDK 7.0.5와 Ninja가 필요합니다.

```powershell
.\tools\web\build.ps1 -Source . -Target bidulgi_player -Build build-web-player   # 처음 한 번
.\Bin\bdg.exe new MyWeb --template webrunner
.\Bin\bdg.exe build --platform web --project MyWeb
.\Bin\bdg.exe serve MyWeb\Builds\Web-Development                                 # http://localhost:8080/
```

자세한 준비 방법은 [웹 내보내기](Docs/architecture/web-export.md)에 있습니다.

<img src="Docs/images/web-runner.jpg" width="100%" alt="Chrome에서 도는 webrunner 게임">

## 🤖 bdg CLI와 AI

<img src="docs-media/svg/cli-demo.svg" width="100%" alt="bdg CLI 데모: bdg new, bdg query --json, bdg set --dry-run --json, bdg shot">

| 명령 | 하는 일 |
|---|---|
| `bdg outline` · `query` · `view` · `schema` | 장면과 컴포넌트 읽기 |
| `bdg set` · `add` · `del` · `addcomp` | 장면 고치기. `--dry-run`이면 바뀔 내용만 보여 줍니다 |
| `bdg doctor` · `validate` · `refs` · `unused` | 프로젝트 점검, 깨진 참조와 안 쓰는 에셋 찾기 |
| `bdg shot --quality 높음` | 장면 사진을 찍고 파일 경로 출력 |
| `bdg build --check` | 빌드하지 않고 문제와 고치는 법만 보여 줍니다 |
| `bdg mcp` | AI 에이전트가 붙는 **MCP 서버** ([연결 방법](Docs/features/mcp.md)) |

모든 명령에 `--json`을 붙이면 결과와 오류가 JSON 한 개로 나옵니다. 전체 목록은 [bdg 명령줄](Docs/api/cli.md)에 있습니다. AI가 읽을 엔진 안내는 [`Docs/llms.txt`](Docs/llms.txt)에 있고, FPS 같은 게임 템플릿에는 `AGENTS.md`가 들어 있습니다.

## 📍 로드맵

| 분야 | 끝난 것 | 남은 것 |
|---|---|---|
| **에디터와 데이터** | 명령 버스, JSONL 장면, 프리팹, 허브, 패키지, Python 에디터 도구 | 여러 명이 함께 편집하기 |
| **그래픽** | PBR, 전역 조명 기본 단계, 2026년 12월 업그레이드 8가지, 데칼, GPU 컬링, 광선 그림자·반사·간접광(기본 꺼짐) | 큰 세계를 나눠 불러오기 |
| **2D** | 스프라이트, 2D 카메라, 그림 애니메이션, 타일맵, Box2D | |
| **적 AI와 소리** | 길찾기, 행동 트리, 감지, 소리 가림과 울림 | |
| **게임 UI** | 디자이너, 완성품 화면, 스타일, OnGUI | 실제 게임패드·터치 기기 확인 |
| **게임 코드** | C#, Graph, Lua, C++ 모듈 | 게임 모드(mod) 지원 |
| **멀티플레이** | 복제, RPC, 예측, 전용 서버 | LAN 방 찾기, 롤백 넷코드 |
| **플랫폼** | Windows, 웹 | Android (보류) |

## 📚 문서

| 찾는 것 | 문서 |
|---|---|
| **처음 배우기** | [문서 첫 화면](Docs/README.md) · [설치](Docs/guide/01-install.md) · [에디터 둘러보기](Docs/guide/02-editor-tour.md) · [첫 게임](Docs/guide/03-first-game.md) |
| **코드 쓰기** | [쉬운 API](Docs/features/easy-api.md) · [언어별 문법](Docs/features/code-syntax.md) · [C# API](Docs/api/csharp.md) · [컴포넌트](Docs/api/components.md) |
| **엔진 구조** | [전체 구조](Docs/architecture/overview.md) · [명령 버스](Docs/architecture/command-bus-and-reflection.md) · [스크립팅](Docs/architecture/scripting.md) · [데이터 형식](Docs/features/data-formats.md) |
| **진행 상황** | [작업 대기열](Docs/QUEUE.md) · [그래픽 업그레이드](Docs/planning/graphics-upgrades-2026-12.md) · [결정 기록](Docs/planning/decisions.md) |

## 💬 커뮤니티

- 질문과 이야기는 [ZIP 디스코드](https://discord.gg/fQasmAYw9D)에서 편하게 해 주세요.
- **버그 제보**: 에디터에서 `Ctrl+Shift+B`를 누르면 스크린샷, 로그, 시스템 정보가 폴더에 모이고 [이슈 양식](https://github.com/O3O-2022/Bidulgi-Engine/issues/new?template=bug_report.yml)이 열립니다. 자동으로 올라가는 것은 없습니다.
- **기능 제안**: [이 양식](https://github.com/O3O-2022/Bidulgi-Engine/issues/new?template=feature_request.yml)으로 보내 주세요.

## 📄 라이선스

[MIT](LICENSE) © Bidulgi Engine contributors. 외부 라이브러리는 각 프로젝트의 라이선스를 따릅니다. 사진 속 장면은 Amazon Lumberyard Bistro(Open Research Content Archive, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/))이며, 원본 에셋은 이 저장소에 없습니다.
