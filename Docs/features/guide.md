# 가이드 (UX-2)

처음 쓰는 사람이 첫 게임을 끝까지 만들 수 있게 왼쪽에 **가이드** 탭을 띄웁니다. 예전 첫 실행 튜토리얼(카메라 움직이기 → … → 저장)을 이 가이드로 바꿨습니다. 코드: `Engine/Runtime/Tutorial.*`(단계 · 체크 · 대신 해 줘 · 말풍선), `Engine/Runtime/GuidePanel.*`(탭).

## 6단계

| # | 단계 | 다 됐다고 보는 때 (장면을 보고 판단) | 대신 해 줘 |
|---|---|---|---|
| 1 | 바닥과 벽 놓기 | 이름이 floor/ground/바닥이거나 Plane 메시인 물체 + 이름이 wall/벽인 물체 | 바닥(Plane, 충돌체)이 없으면 넣고, 벽(Cube, 충돌체)을 넣음 |
| 2 | 플레이어 놓기 | 이름이 player/플레이어인 물체 | Player(Cylinder + Capsule 충돌체) |
| 3 | 플레이어를 움직이기 | 플레이어에 LuaBehaviour / GraphBehaviour / 이름에 Move·Controller가 든 컴포넌트 | `Assets/Scripts/PlayerMove.lua`(WASD 걷기, Space 뛰기)를 쓰고 붙임 |
| 4 | 적 만들기 | 이름이 enemy/적인 물체 | Enemy(Cube, 충돌체) |
| 5 | 점수 화면 만들기 | UICanvas 아래 Text UIElement | HUD 캔버스 + Score 텍스트 "점수 0" |
| 6 | exe로 내보내기 | 이번 실행에서 빌드를 한 번 함 | 빌드 |

- 순서와 상관없이 체크됩니다. 열린 단계는 아직 안 된 첫 단계입니다.
- **위치 보기**: 눌러야 할 곳(GameObject 메뉴 · 컴포넌트 추가 · 빌드 버튼)에 테두리와 흰 말풍선을 띄웁니다. 아무 데나 누르면 사라집니다.
- **대신 해 줘**: 단계를 명령으로 실행합니다. 한 단계 = 되돌리기 한 번(Ctrl+Z). 3단계가 만든 스크립트 파일도 되돌리기로 지워집니다(`guidefile` 명령).
- **닫기** (가이드 위쪽 오른쪽): 탭이 사라지고 다음부터 안 뜹니다. **Help > 가이드**로 언제든 다시 엽니다.
- 가이드가 만든 장면에는 문제 탭에 뜨는 문제가 없습니다(검사로 확인).

## 검사

- 단위: `Tests/GuideTests.cpp` — 장면 → 체크, 단계마다 대신 해 줘 = 되돌리기 한 번(Dump가 그대로 돌아옴), PlayerMove.lua가 컴파일됨, 새 프로젝트(basic3d)는 0단계부터.
- 에디터: `BDG_GUIDE_TEST=1`(+`BDG_TUTORIAL=1`, `bdg new` 프로젝트에서, `--frames 200`) → `guide test: opened=1 point=1 doit=1 undo=1 closed=1 reopen=1 fit=1`. `=before`는 말풍선이 뜬 데서 멈춤. 두 배율 모두 CI에서 돕니다.

## 남은 것

- 체크는 이름과 컴포넌트로 하므로, 이름을 전혀 다르게 붙이면(예: "땅") 체크되지 않습니다.
- 6단계는 이번 실행에서 빌드했는지만 봅니다(다시 열면 다시 해야 함).
- C# 게임(fps · platformer 템플릿)에서도 3단계는 Lua 스크립트를 붙입니다.
