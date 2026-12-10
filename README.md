<div align="center">

<img src="docs-media/banner.png" width="100%" alt="Bidulgi Engine banner">

# Bidulgi Engine (비둘기 엔진)

**AI 친화적인 텍스트 기반 범용 게임 엔진**
겉은 유니티처럼 쉽게, 속은 언리얼처럼 단단하게, 도구는 블렌더처럼.

[![CI](https://github.com/O3O-2022/Bidulgi-Engine/actions/workflows/ci.yml/badge.svg)](https://github.com/O3O-2022/Bidulgi-Engine/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-f59e32.svg)](LICENSE)
![Status](https://img.shields.io/badge/status-pre--alpha-5f6670.svg)
![C++20](https://img.shields.io/badge/C%2B%2B-20-4b8ee6.svg)
![Platform](https://img.shields.io/badge/platform-Windows%20%7C%20Android%20%7C%20Web%20(planned)-72c04e.svg)
[![Discord](https://img.shields.io/badge/Discord-%EC%B0%B8%EC%97%AC%ED%95%98%EA%B8%B0-5865F2?logo=discord&logoColor=white)](https://discord.gg/fQasmAYw9D)

<img src="docs-media/bidulgi-intro.gif" width="900" alt="Bidulgi Editor (M0) — editor, gallery, Korean IME, live tokens, 10k rects">

🎬 [소개 영상 (MP4, 24초)](docs-media/bidulgi-intro.mp4)

</div>

> ⚠️ **프리알파입니다.** 에디터·3D 렌더링·C# 스크립팅·물리·애니메이션·멀티플레이·빌드가 동작하지만 API는 아직 바뀝니다. 진행 상황은 [작업 대기열](Docs/QUEUE.md)에서 볼 수 있습니다.

---

## 왜 비둘기 엔진인가

| | 비둘기 엔진 |
|---|---|
| 🤖 **AI와 사람이 같은 방식으로** | UI·터미널·AI 에이전트가 모두 같은 **명령 버스**로 편집합니다. 하나의 Undo, `--dry-run`, MCP 서버, 자동 생성되는 `AGENTS.md` |
| 📄 **모든 데이터는 텍스트** | 씬·프리팹·그래프를 **JSONL**(한 줄에 오브젝트 하나)로 저장. git에서 diff·병합이 되고, AI가 적은 토큰으로 읽고 고칩니다. 배포 빌드는 바이너리로 쿠킹 |
| 🧩 **다섯 언어, 하나의 규칙** | **C#**(유니티 문법) · **C++**(언리얼식 매크로) · **Graph**(비주얼 스크립팅) · **Lua**(Luau) · **Python**(에디터·도구). 모두 같은 생명주기 이름과 C API 허브로 만남 |
| 🎚️ **최소부터 최고까지** | 5단계 품질(최소·낮음·보통·높음·최고). 같은 장면이 오래된 휴대폰부터 RTX 2060급 GPU까지 (레이 트레이싱은 아직 없음) |
| 🇰🇷 **한글 IME 1급 지원** | 자체 UI 프레임워크가 조합 중 글자·후보 창 위치까지 처리. M0의 완료 조건 |
| 🔓 **MIT 라이선스** | 로열티 없음. 템플릿 코드는 0BSD, 템플릿 에셋은 CC0 |

## 지금 동작하는 것

| **Amazon Lumberyard Bistro** (268만 삼각형, 품질 "최고") | **Bistro 거리** |
|---|---|
| <img src="docs-media/shots/bistro.jpg" alt="Bistro at ultra quality"> | <img src="docs-media/shots/bistro2.jpg" alt="Bistro street"> |
| **Crytek Sponza** (실시간 GI 1차, 볼류메트릭 포그) | **애니메이션 몽타주** — 섹션, Notify, Notify State |
| <img src="docs-media/shots/sponza.jpg" alt="Sponza"> | <img src="docs-media/shots/anim-montage.jpg" alt="Animation montage with notify states"> |
| **관절 키 레이어** — 원본 위에 덮어쓰는 키(언리얼식) | |
| <img src="docs-media/shots/anim-key.jpg" alt="Additive key layer"> | |
| **비주얼 스크립팅** — `.graph`(JSONL), 식 노드, Callable 호출, 직각 와이어 | **에디터** — Level 작업 공간, 뷰포트 도구줄(스냅·카메라 속도·보기 모드) |
| <img src="docs-media/shots/graph.jpg" alt="Graph editor"> | <img src="docs-media/shots/level.jpg" alt="Level editor"> |

**렌더링** — OpenGL 4.5 포워드+ PBR, 캐스케이드 그림자, SSAO, SSR, TAA, 볼류메트릭 포그·갓레이, 포스트 프로세스 볼륨(블룸·노출·DOF·렌즈 플레어), 지형(청크 LOD·브러시)·풀·나무, 반사 프로브, 실시간 GI 1차(CPU 추적 프로브), 품질 5단계(최소~최고), 보기 모드(Lit·Unlit·와이어프레임 등)

**에디터** — 도킹, 명령 버스 + Undo, Hierarchy 트리, Inspector(수식·라벨 끌기·색 선택기), 썸네일·미리보기, FBX·OBJ·glTF 임포트, 언리얼식 뷰포트 도구줄(스냅·카메라 속도), 플레이 모드(일시정지·한 프레임·시간 배율), 한글 IME, 좁은 화면 대응, 버그 제보

**게임 코드** — C# 핫 리로드(유니티식 이름, `async` 기다리기), 비주얼 스크립팅 Graph(VM + 그래프 에디터), 함수 리플렉션(`BFUNCTION(Callable)`)

**게임 기능** — Jolt 물리(레이캐스트·조인트·래그돌), 입력 액션, 오디오(사운드 큐), 프리팹, 파티클, 세이브·로드, 런타임 게임 UI(SDF 한글), 카메라 흔들림

**애니메이션** — 스켈레탈 애니메이션, 블렌드 스페이스, IK(발·Look-At), **관절 키 레이어·몽타주·Anim Notify·Anim Notify State**(언리얼식)

**멀티플레이** — ENet 전송층, 서버 권한 복제(`[Replicated]`·RPC), 예측·보간, 리슨·전용 서버, 에디터에서 플레이어 1~4명 실행

**빌드·AI** — `bdg build`로 exe 내보내기, 템플릿(FPS·3인칭·2D 플랫포머·아레나), `bdg` CLI(모든 명령 `--json`), `bdg shot`(사진), MCP 서버, 자동 생성 [API 레퍼런스](Docs/llms.txt)

<details><summary>M0 초기 화면 (UI 프레임워크)</summary>

| 에디터 (M0) | 부품 갤러리 + 한글 입력 |
|---|---|
| <img src="docs-media/shots/editor.png" alt="Editor"> | <img src="docs-media/shots/ime.png" alt="Gallery with Korean IME"> |
| **토큰 실시간 반영** | **사각형 1만 개 = 드로우콜 1번** |
| <img src="docs-media/shots/theme.png" alt="Live design tokens"> | <img src="docs-media/shots/stress.png" alt="10k rect stress test"> |

</details>

## 전체 창 시안 (v0.3)

<img src="docs-media/windows-v0.3.png" width="900" alt="Hub, Graph, Material editor, dialogs">

허브, 새 프로젝트, 에디터(Level·Graph·Animation·UI Designer·Scripting), 머티리얼·텍스처·데이터 테이블, 프로젝트 설정, 환경설정·테마, 빌드, 프로파일러, 패키지, AI 패널, 대화상자까지 19개 화면: [prototype/v0.3/all-windows.html](prototype/v0.3/all-windows.html)

## 코드 모양 (계획)

```csharp
using Bidulgi;

public class Coin : Behaviour
{
    [Edit] public float spinSpeed = 90f;
    [Edit] public int value = 1;

    void Update(float dt) => transform.Rotate(0, spinSpeed * dt, 0);

    void OnTriggerEnter(Collider other)
    {
        if (!other.gameObject.HasTag("Player")) return;
        Game.GetSystem<ScoreSystem>().Add(value);   // C++ 시스템을 그대로 호출
        Destroy(gameObject);
    }
}
```
같은 예제를 C++·Lua·Python·Graph로 쓴 모습은 [언어별 문법](Docs/features/code-syntax.md)에 있습니다.

## 빌드

필요한 것: Windows, Visual Studio 2022(C++ 데스크톱), CMake 3.24+, git

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target BidulgiEditor
.\Bin\BidulgiEditor.exe        # F1: 부품 갤러리 화면
```
테스트 스위치와 자세한 안내는 [Docs/QUEUE.md §0](Docs/QUEUE.md)에 있습니다.

## 로드맵

| 단계 | 내용 | 상태 |
|---|---|---|
| **M0** 기반 | 창, RHI, 2D 렌더러, 글자, UI 프레임워크, 한글 입력 | 🟢 완료 |
| **M1** 에디터 골격 | 도킹, 리플렉션, 명령 버스 + Undo, 핸들 | 🟢 완료 |
| **M2** 씬과 에셋 | JSONL 씬, 에셋 GUID, Hierarchy·Inspector, `bdg` CLI | 🟢 완료 |
| **M3** 3D | PBR, 그림자, 기즈모, 플레이 모드, TAA·SSR·포그·지형 | 🟢 완료 (GI는 진행 중) |
| **M4~M5** 스크립팅 | C# 핫 리로드 ✓, Graph ✓, Lua, Python | 🟡 진행 중 |
| **M6~M7** 게임 기능 | 프리팹·물리·오디오·입력·파티클·애니메이션 ✓, 타임라인·UI 디자이너 | 🟡 진행 중 |
| **1.0** | 허브, 템플릿, Android·Web, Halo GI Tier 0 | ⚪ |
| **멀티플레이** | 서버 권한 복제, RPC, 전용 서버 ✓ / 공동 편집 | 🟡 1차 완료 |
| **이후** | 모드 지원, 실시간 공동 편집, 오픈월드·GPU 물리 | ⚪ |

## 문서

- [기획 문서 전체](Docs/README.md) · [결정 기록](Docs/planning/decisions.md) · [작업 대기열](Docs/QUEUE.md)
- 구조: [전체 구조](Docs/architecture/overview.md) · [렌더링과 품질 단계](Docs/architecture/rendering-and-platforms.md) · [스크립팅](Docs/architecture/scripting.md) · [물리](Docs/architecture/physics.md)
- 기능: [데이터 형식](Docs/features/data-formats.md) · [에디터 UI](Docs/features/editor-ui.md) · [AI 에이전트 연동](Docs/features/agent-integration.md) · [전역 조명](Docs/features/global-illumination.md) · [애니메이션](Docs/features/animation.md) · [비주얼 스크립팅](Docs/features/visual-scripting.md) · [멀티플레이](Docs/features/multiplayer.md)

## 버그 제보

- **에디터에서 `Ctrl+Shift+B`** (또는 상태 줄의 **버그 제보** 버튼)를 누르면, 스크린샷·로그·시스템 정보가 `BugReports/<날짜>/` 폴더에 모이고 시스템 정보가 채워진 [GitHub 이슈 양식](https://github.com/O3O-2022/Bidulgi-Engine/issues/new?template=bug_report.yml)이 열립니다. 폴더의 파일을 확인한 뒤 끌어다 놓기만 하면 됩니다. 사용자 폴더·이름은 `%USERPROFILE%`·`%USERNAME%`으로 바뀌고, 30일 지난 보고서는 지워집니다.
- 자동으로 업로드되는 것은 없습니다. 올리기 전에 파일 내용을 확인할 수 있습니다.
- 질문이나 가벼운 이야기는 [ZIP 디스코드](https://discord.gg/fQasmAYw9D)에서 편하게 해 주세요.
- 기능 제안은 [여기](https://github.com/O3O-2022/Bidulgi-Engine/issues/new?template=feature_request.yml)로 보내 주세요.

## 라이선스

[MIT](LICENSE) © Bidulgi Engine contributors. 외부 라이브러리(SDL3, FreeType, yyjson, glad)의 라이선스는 각 프로젝트를 따릅니다.