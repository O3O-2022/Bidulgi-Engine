<div align="center">

<img src="docs-media/svg/hero.svg" width="100%" alt="Bidulgi Engine — 비둘기 엔진. AI와 사람이 같은 명령으로 만드는, 모든 데이터가 텍스트인 게임 엔진">

**C++20 게임 엔진 + 에디터** — 텍스트(JSONL) 데이터 · C# / Graph / Lua · `bdg` CLI · MCP 서버

[![CI](https://github.com/O3O-2022/Bidulgi-Engine/actions/workflows/ci.yml/badge.svg)](https://github.com/O3O-2022/Bidulgi-Engine/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-f59e32.svg)](LICENSE)
![Status](https://img.shields.io/badge/status-pre--alpha-5f6670.svg)
![C++20](https://img.shields.io/badge/C%2B%2B-20-4b8ee6.svg)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Android%20%7C%20Web%20(planned)-72c04e.svg)
[![Discord](https://img.shields.io/badge/Discord-%EC%B0%B8%EC%97%AC%ED%95%98%EA%B8%B0-5865F2?logo=discord&logoColor=white)](https://discord.gg/fQasmAYw9D)

[작동 원리](#-작동-원리) · [기능 둘러보기](#-기능-둘러보기) · [빠른 시작](#-빠른-시작) · [bdg CLI와 AI](#-bdg-cli와-ai) · [로드맵](#-로드맵) · [문서](#-문서) · [커뮤니티](#-커뮤니티)

</div>

<img src="docs-media/readme/editor.jpg" width="100%" alt="비둘기 에디터 — Level 작업 공간, 계층·인스펙터·뷰포트 도구줄">

> [!WARNING]
> **프리알파입니다.** 에디터·3D 렌더링·스크립팅·물리·애니메이션·멀티플레이·빌드가 동작하지만 API와 파일 형식은 아직 바뀝니다. 진행 상황은 [작업 대기열](Docs/QUEUE.md)에 있습니다.

## 🧭 작동 원리

<img src="docs-media/svg/how-it-works.svg" width="100%" alt="에디터 UI, bdg CLI, AI 에이전트가 모두 같은 명령 버스를 거쳐 JSONL 씬을 고칩니다">

에디터의 버튼, 터미널의 `bdg`, MCP로 붙은 AI 에이전트가 **같은 명령 버스**로 편집합니다. 그래서 누가 고치든 Undo가 하나이고, `--dry-run`으로 미리 볼 수 있고, 결과는 git에서 읽히는 **텍스트(JSONL)** 로 남습니다.

| | |
|---|---|
| 🤖 **AI와 사람이 같은 방식으로** | UI·CLI·AI가 같은 명령 버스. 하나의 Undo, `--dry-run`, 모든 명령 `--json`, MCP 서버, 프로젝트마다 `AGENTS.md` |
| 📄 **모든 데이터는 텍스트** | 씬·프리팹·그래프·시퀀스·UI를 **JSONL**(한 줄에 오브젝트 하나)로 저장 → git diff·병합·리뷰가 됩니다. 배포 빌드는 바이너리로 쿠킹 |
| 🧩 **세 가지 게임 코드** | **C#**(핫 리로드, 유니티식 이름) · **Graph**(비주얼 스크립팅) · **Lua**. 같은 생명주기 이름과 같은 쉬운 API |
| 🎚️ **최소부터 최고까지** | 품질 5단계(최소·낮음·보통·높음·최고). 같은 장면을 저사양부터 RTX 2060급까지 (레이 트레이싱은 없음) |
| 🇰🇷 **한글 1급 지원** | 자체 UI 프레임워크가 한글 조합·후보 창까지 처리. 에디터와 게임 UI 모두 |
| 🔓 **MIT 라이선스** | 로열티 없음. 템플릿 코드는 0BSD, 템플릿 에셋은 CC0 |

## 🎬 기능 둘러보기

### 렌더링

| | |
|---|---|
| <img src="docs-media/readme/bistro-street.jpg" alt="Amazon Lumberyard Bistro 거리, 품질 최고"> | <img src="docs-media/readme/bistro-tree.jpg" alt="Bistro 광장의 나무와 그림자"> |
| **Amazon Lumberyard Bistro** — 268만 삼각형, 품질 "최고" | 캐스케이드 그림자 · SSAO · TAA |
| <img src="docs-media/readme/sponza.jpg" alt="Crytek Sponza, 볼류메트릭 포그"> | <img src="docs-media/readme/bistro-day.jpg" alt="Bistro 낮 장면"> |
| **Crytek Sponza** — 볼류메트릭 포그·갓레이, 실시간 GI 1차 | SSR · 포스트 프로세스 볼륨 · 노출 |

OpenGL 4.5 **포워드+ PBR**, 캐스케이드 그림자, SSAO, SSR, TAA, 볼류메트릭 포그, 포스트 프로세스 볼륨(블룸·노출·DOF·렌즈 플레어), 지형(청크 LOD·브러시)과 풀·나무, 반사 프로브, 보기 모드(Lit·Unlit·와이어프레임 등). **전역 조명(GI)은 1차 구현으로 아직 진행 중**입니다.

### 에디터와 비주얼 스크립팅

<img src="docs-media/readme/graph.jpg" width="100%" alt="Graph 에디터 — 식 노드, Callable 호출, 직각 와이어">

도킹 레이아웃, 명령 버스 + Undo, 계층·인스펙터(수식 입력·라벨 끌기·색 선택기), 썸네일 미리보기, FBX·OBJ·glTF 임포트, 언리얼식 뷰포트 도구줄(스냅·카메라 속도), 플레이 모드(일시정지·한 프레임·시간 배율), 유니티/언리얼 단축키 선택. **Graph**는 `.graph`(JSONL) 파일로 저장되고, 식 노드(`speed*dt`)와 C++ `BFUNCTION(Callable)` 호출을 씁니다.

### 애니메이션 — 언리얼식 편집

| | |
|---|---|
| <img src="docs-media/readme/anim-keys.jpg" alt="관절 키 레이어 편집"> | <img src="docs-media/readme/anim-montage.jpg" alt="몽타주 섹션과 Notify State"> |
| **관절 키 레이어** — 원본 클립 위에 덮어쓰는 키 | **몽타주 · Notify · Notify State** |
| <img src="docs-media/readme/animgraph.jpg" alt="Anim Graph 상태 머신"> | <img src="docs-media/readme/sequencer.jpg" alt="시퀀서 트랙"> |
| **Anim Graph** — 상태 머신·포즈 그래프·실행 중 디버깅 | **시퀀서** — 트랜스폼·카메라 컷·이벤트 트랙 |

스켈레탈 애니메이션, 블렌드 스페이스, 발 IK·Look-At. 시퀀스(`.sequence`)도 JSONL입니다.

### 게임 UI와 게임 기본 기능

| | |
|---|---|
| <img src="docs-media/readme/ui-designer.jpg" alt="UI 디자이너"> | <img src="docs-media/readme/settings.jpg" alt="게임 설정 메뉴"> |
| **UI 디자이너** — 런타임 게임 UI(SDF 한글), `.ui` 파일 | **설정 메뉴** — 품질·해상도·키 재설정·음량·언어·자막, 세이브 슬롯 |

### 프로젝트 허브, 스플라인, 디버그 도구

<img src="docs-media/readme/hub.jpg" width="100%" alt="프로젝트 허브 — 최근 프로젝트와 템플릿">

| | |
|---|---|
| <img src="docs-media/readme/spline.jpg" alt="스플라인 도구"> | <img src="docs-media/readme/debug.jpg" alt="디버그 그리기와 콘솔"> |
| **스플라인** — Spline·SplineMesh·SplineScatter·SplineFollower | **디버그 그리기** — `Debug.DrawLine/Box/Sphere…`, 콘솔, 상태 디버거 |

<details>
<summary><b>그 밖에 동작하는 것</b></summary>

- **게임 기능** — Jolt 물리(레이캐스트·조인트·래그돌), 입력 액션(패드 포함), 오디오(3D·믹서), 프리팹·오버라이드, 파티클, 세이브·로드, 카메라 흔들림
- **멀티플레이 (1차)** — ENet 전송, 서버 권한 복제(`[Replicated]`·RPC), 예측·보간, 리슨·전용 서버, 에디터에서 플레이어 1~4명 실행
- **빌드** — `bdg build`로 exe 내보내기(`--check` 사전 검사), 템플릿(빈·기본 3D·2D·FPS·3인칭·2D 플랫포머·멀티플레이 아레나)
- **도구** — C# 디버거 연결(DAP), 프로파일러, 버그 제보(`Ctrl+Shift+B`)

</details>

## 🚀 빠른 시작

필요한 것: Windows, Visual Studio 2022(C++ 데스크톱), CMake 3.24+, Python 3, git. C# 스크립팅에는 .NET 8 SDK(없으면 C#만 빠지고 엔진은 빌드됩니다).

```powershell
git clone https://github.com/O3O-2022/Bidulgi-Engine.git
cd Bidulgi-Engine
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\Bin\BidulgiEditor.exe          # 프로젝트 없이 켜면 허브가 열립니다
```

템플릿으로 바로 시작하려면:

```powershell
.\Bin\bdg.exe new MyGame --template fps   # basic3d · empty · fps · platformer2d · thirdperson · arena
```

허브에서 `MyGame` 폴더를 열고 **플레이**를 누르면 됩니다. 테스트 스위치(`BDG_*`)와 자세한 안내는 [작업 대기열 §0](Docs/QUEUE.md)에 있습니다.

### 코드 모양

FPS 템플릿의 스크립트를 줄인 것입니다. 같은 이름 규칙을 Graph와 Lua에서도 씁니다.

```csharp
using Bidulgi;

public class Target : Behaviour {
  [Edit, Range(1, 100)] int points = 1;
  [Auto] Rigidbody? body = null;

  public void Hit(Projectile bullet, Collision c) {
    body?.AddImpulse(c.normal * bullet.Impulse);
    Vfx.Play("Spark", c.point);
    Audio.Play("Audio/Hit.wav", at: c.point);
    ScoreKeeper.Add(points, gameObject.Name);
    Destroy(gameObject, after: 1.5f);
  }
}
```

```lua
local M = Behaviour { rebinding = "" }
function M.OnResume(self) UI.Close("PauseMenu") end   -- UI 디자이너 버튼의 onClick
```

다른 언어로 쓴 모습: [언어별 문법](Docs/features/code-syntax.md) · [쉬운 API](Docs/features/easy-api.md)

## 🤖 bdg CLI와 AI

<img src="docs-media/svg/cli-demo.svg" width="100%" alt="bdg CLI 데모: bdg new, bdg query --json, bdg set --dry-run --json, bdg shot">

`bdg`는 에디터와 **같은 명령 버스**를 쓰는 명령줄 도구입니다. 모든 명령이 `--json`으로 결과·오류를 JSON 한 개로 돌려줘서 스크립트와 AI 에이전트가 쓰기 좋습니다.

| 명령 | 하는 일 |
|---|---|
| `bdg new <dir> --template fps` | 템플릿으로 새 게임 프로젝트 |
| `bdg view` · `outline` · `query` · `schema` | 씬 읽기 (적은 토큰으로) |
| `bdg set` · `add` · `del` · `addcomp` (`--dry-run`) | 씬 고치기, 적용 전 diff 미리 보기 |
| `bdg validate` · `refs` · `unused` | 검사·참조 찾기 |
| `bdg shot --quality 높음` | 장면 사진을 찍고 파일 경로 출력 |
| `bdg build --check` | 게임 exe 빌드, 실패 원인을 한 줄로 |
| `bdg mcp` | **MCP 서버** — AI 에이전트가 stdio로 붙음 ([안내](Docs/features/mcp.md)) |

AI가 읽을 문서도 자동으로 만듭니다: [API 레퍼런스 `Docs/llms.txt`](Docs/llms.txt), 템플릿마다 `AGENTS.md`.

## 📍 로드맵

| 단계 | 내용 | 상태 |
|---|---|---|
| **M0~M2** 기반·에디터·씬 | UI 프레임워크·한글 입력, 도킹·리플렉션·명령 버스, JSONL 씬·에셋·`bdg` CLI | 🟢 완료 |
| **M3** 3D | PBR, 그림자, 기즈모, 플레이 모드, TAA·SSR·포그·지형 | 🟢 완료 · GI는 1차/진행 중 |
| **M4~M5** 스크립팅 | C# 핫 리로드·디버거 ✓, Graph ✓, Lua ✓, Python 에디터 도구 | 🟡 진행 중 |
| **M6~M7** 게임 기능 | 물리·오디오·입력·프리팹·파티클 ✓, 애니메이션·Anim Graph·시퀀서 ✓, UI 디자이너 ✓, 스플라인 ✓ | 🟡 진행 중 |
| **멀티플레이** | 서버 권한 복제, RPC, 전용 서버 ✓ / 공동 편집 | 🟡 1차 완료 |
| **1.0** | 허브·템플릿 ✓, Android·Web, GI Tier 0(라이트맵·프로브), 패키지 | ⚪ 예정 |
| **이후** | 모드 지원, 실시간 공동 편집, 오픈월드·GPU 물리 | ⚪ 예정 |

## 📚 문서

- [기획 문서 전체](Docs/README.md) · [결정 기록](Docs/planning/decisions.md) · [작업 대기열](Docs/QUEUE.md)
- 구조: [전체 구조](Docs/architecture/overview.md) · [렌더링과 품질 단계](Docs/architecture/rendering-and-platforms.md) · [스크립팅](Docs/architecture/scripting.md) · [물리](Docs/architecture/physics.md)
- 기능: [데이터 형식](Docs/features/data-formats.md) · [에디터 UI](Docs/features/editor-ui.md) · [AI 에이전트 연동](Docs/features/agent-integration.md) · [MCP](Docs/features/mcp.md) · [전역 조명](Docs/features/global-illumination.md) · [애니메이션](Docs/features/animation.md) · [시퀀서](Docs/features/sequencer.md) · [비주얼 스크립팅](Docs/features/visual-scripting.md) · [UI 위젯](Docs/features/ui-widgets.md) · [스플라인](Docs/features/spline.md) · [멀티플레이](Docs/features/multiplayer.md)

<details>
<summary>초기 화면 기록 (M0 UI 프레임워크, v0.3 창 시안)</summary>

<img src="docs-media/bidulgi-intro.gif" width="900" alt="Bidulgi Editor M0 — 에디터, 부품 갤러리, 한글 IME, 실시간 토큰, 사각형 1만 개"><br>
🎬 [소개 영상 (MP4, 24초)](docs-media/bidulgi-intro.mp4) · 19개 화면 시안: [prototype/v0.3/all-windows.html](prototype/v0.3/all-windows.html)

</details>

## 💬 커뮤니티

- 질문이나 가벼운 이야기는 [ZIP 디스코드](https://discord.gg/fQasmAYw9D)에서 편하게 해 주세요.
- **버그 제보**: 에디터에서 `Ctrl+Shift+B`(또는 상태 줄의 **버그 제보**)를 누르면 스크린샷·로그·시스템 정보가 `BugReports/<날짜>/`에 모이고, 시스템 정보가 채워진 [이슈 양식](https://github.com/O3O-2022/Bidulgi-Engine/issues/new?template=bug_report.yml)이 열립니다. 자동으로 올라가는 것은 없고, 사용자 이름·폴더는 가려집니다.
- **기능 제안**: [여기](https://github.com/O3O-2022/Bidulgi-Engine/issues/new?template=feature_request.yml)로 보내 주세요.

## 📄 라이선스

[MIT](LICENSE) © Bidulgi Engine contributors. 외부 라이브러리(SDL3, FreeType, yyjson, glad, Jolt, ENet, miniaudio 등)는 각 프로젝트의 라이선스를 따릅니다. 화면의 Bistro·Sponza 장면은 각 원작자의 공개 샘플이며 이 저장소에 포함되지 않습니다.
