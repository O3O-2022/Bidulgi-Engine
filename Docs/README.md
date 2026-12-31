# 비둘기 엔진 (Bidulgi Engine) 문서

AI 에이전트와 사람이 같은 방식으로 다루는 범용 게임 엔진의 문서입니다.
**엔진을 처음 써 본다면 바로 아래 안내서부터**, 엔진이 어떻게 만들어졌는지 궁금하다면 그 아래 설계 문서를 보세요.

<img src="../docs-media/svg/doc-map.svg" width="100%" alt="문서 지도: Docs/README.md에서 시작해 처음이라면(안내서 10개)과 엔진 설계 문서(기획·구조·기능·API)로 나뉩니다">

## 처음이라면 — 따라 하는 안내서

한 장에 한 가지 일을, 번호 붙은 단계와 화면 사진으로 설명합니다. 순서대로 읽으면 첫 게임을 exe로 내보낼 때까지 갑니다.

| | 안내서 | 이런 걸 배웁니다 |
|---|---|---|
| 1 | [설치와 첫 프로젝트](guide/01-install.md) | 빌드, 허브에서 템플릿으로 프로젝트 만들기, 플레이 |
| 2 | [에디터 둘러보기](guide/02-editor-tour.md) | 화면의 각 부분 이름과 하는 일 |
| 3 | [첫 게임 만들기](guide/03-first-game.md) | 물체 놓기, 스크립트(Lua·C#·Graph), 메뉴 UI, exe 빌드 |
| 4 | [애니메이션](guide/04-animation.md) | 관절 키, 몽타주, Notify, Anim Graph, IK·래그돌 |
| 5 | [Graph 비주얼 스크립팅](guide/05-graph.md) | 노드 놓기, 연결, 식 노드, C++ 함수 부르기 |
| 6 | [UI 디자이너](guide/06-ui-designer.md) | 게임 화면(.ui) 만들기, 버튼과 스크립트 연결 |
| 7 | [시퀀서와 스플라인](guide/07-sequencer-spline.md) | 컷신 트랙, 곡선 길·울타리·카메라 경로 |
| 8 | [디버깅](guide/08-debugging.md) | 콘솔, 디버그 그리기, 실행 중 상태, 프로파일러 |
| 9 | [패키지](guide/09-packages.md) | 패키지 추가·고정·Embed |
| 10 | [AI와 bdg CLI·MCP](guide/10-ai-cli-mcp.md) | 명령줄로 장면 읽고 고치기, AI 에이전트 연결 |

## 엔진 설계 문서

기획·구조·기능별 상세 문서입니다. 파일 형식과 내부 동작이 실제로 쓰는 형식 그대로 적혀 있습니다.

> 엔진 이름: **비둘기 엔진** (영문 Bidulgi Engine, 2026-11-22 최종 확정). CLI는 `bdg`, C++ 매크로 접두어는 `B`(`BCLASS`), Python 모듈은 `bidulgi`입니다. UI 시안(`prototype/forge-editor.html`)은 v0.2에서 이름을 바꿀 예정이라 아직 "Forge"로 표시됩니다.

> **다음에 할 일은 [QUEUE.md](QUEUE.md)** (만들 순서대로 정리한 작업 대기열). 새 대화는 이 파일부터 읽습니다.

### 폴더 구성

| 폴더 | 내용 |
|---|---|
| `planning/` | 비전, 로드맵, 기능 백로그, 결정 기록, 시안 계획 |
| `architecture/` | 엔진 내부 구조 (코어, 렌더링·플랫폼, 스크립팅, 명령 버스·리플렉션) |
| `features/` | 기능별 상세 기획 (데이터 형식, 에디터 UI, UI 위젯, 애니메이션 등) |
| `../prototype/` | HTML UI 시안 |


### planning — 기획
- [비전과 목표](planning/vision.md)
- [로드맵](planning/roadmap.md)
- [기능 백로그](planning/backlog.md)
- [결정 기록과 미결 사항](planning/decisions.md)
- [UI 시안 v0.2 계획](planning/mockup-v0.2.md)
- [에디터 디자인 v0.4 (확정: 무채색, 빈틈없이)](planning/design-v0.4.md)
- [편의성·그래프 업그레이드 6가지 (확정)](planning/ux-upgrades-2026-12.md)
- [그래픽 업그레이드 8가지 (확정)](planning/graphics-upgrades-2026-12.md)
- [기획 검토 2026-11-20 (문제점·편의성·추가 기능)](planning/review-2026-11-20.md)
- [다른 상용 엔진에 없는 기능](planning/unique-features.md)
- [위험과 약점 대응 (1.0 범위 확정)](planning/risk-response.md)
- [유니티 + 언리얼 혼합 문제와 정답](planning/unity-unreal-merge.md)
- [디자인 일치 검사 (HTML 시안 ↔ 엔진)](planning/design-parity-test.md)
- [추가 편의 기능 (2026-11-23)](planning/convenience-features.md)
- [다른 엔진에서 겪은 문제와 대응](planning/pain-points.md)
- [대형 게임 트랙 (오픈월드·대형 FPS, 1.0 이후)](planning/large-game-track.md)

### architecture — 구조
- [전체 구조](architecture/overview.md)
- [명령 버스와 리플렉션](architecture/command-bus-and-reflection.md)
- [렌더링과 플랫폼](architecture/rendering-and-platforms.md)
- [스크립팅 (다국어)](architecture/scripting.md)
- [그래프·애니메이션·코드 상호작용](architecture/interop.md)
- [물리 (CPU·GPU 백엔드 교체, 복셀 파괴)](architecture/physics.md)
- [외부 라이브러리·디자인·패키지](architecture/libraries-and-packaging.md)
- [네트워크·공동 편집 대비 점검](architecture/network-readiness.md)

### features — 기능
- [데이터 형식 (씬, 프리팹, 에셋)](features/data-formats.md)
- [2D / 3D 통합](features/2d-3d.md)
- [에디터 UI](features/editor-ui.md) — 전체 창 시안 v0.3: [prototype/v0.3/all-windows.html](../prototype/v0.3/all-windows.html) (19개 화면)
- [프로젝트 설정](features/project-settings.md)
- [UI 위젯 시스템](features/ui-widgets.md)
- [애니메이션 (애니메이션 그래프 + 타임라인)](features/animation.md)
- [비주얼 스크립팅 (그래프)](features/visual-scripting.md)
- [전역 조명 (Halo GI)](features/global-illumination.md)
- [머티리얼과 텍스처 (언리얼식)](features/materials-and-textures.md)
- [그래픽 테스트 씬 (렌더링 기준점)](features/graphics-test-scenes.md)
- [AI 에이전트 연동](features/agent-integration.md)
- [입력 (입력 액션)](features/input.md)
- [언어별 코드 문법 예제](features/code-syntax.md)
- [쉬운 엔진 API (언어별 자주 쓰는 함수)](features/easy-api.md)
- [프로젝트 생성·열기·엔진 버전·템플릿](features/projects-and-templates.md)
- [멀티플레이](features/multiplayer.md)
- [패키지 시스템](features/packages.md)
- [게임 C++ 모듈 (빠른 C++ 반복)](features/native-modules.md)
- [시퀀서](features/sequencer.md) · [스플라인](features/spline.md) · [지형](features/terrain.md) · [파티클](features/particles.md) · [물](features/water.md) · [조명](features/lights.md) · [모션 블러](features/motion-blur.md) · [업스케일](features/upscaling.md) · [광선 추적](features/ray-tracing.md) · [광선 반사](features/ray-reflections.md) · [광선 그림자](features/ray-shadows.md) · [오디오](features/audio.md)
- [빌드와 패키징](features/build-and-packaging.md) · [데이터 테이블](features/data-tables.md) · [C# 디버깅](features/csharp-debugging.md)
- [MCP 서버 (`bdg mcp`)](features/mcp.md)
- [에디터 디자인 시스템 (색·글꼴·간격·부품 규칙)](../design-system/project/README.md) — 새 화면은 모두 이 규칙을 따릅니다

## 문서 작성 규칙

- 한 파일에 한 주제. 길어지면 나눕니다.
- 결정된 내용은 `planning/decisions.md`에 날짜와 함께 기록합니다.
- 파일 형식 예시는 실제로 쓸 형식 그대로 적습니다 (AI가 그대로 따라 쓸 수 있게).
