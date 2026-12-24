# 6. UI 디자이너

[← 문서 처음](../README.md) · [이전: Graph 비주얼 스크립팅](05-graph.md) · [다음: 시퀀서와 스플라인](07-sequencer-spline.md)

게임 화면(메뉴·HUD)을 `.ui` 파일로 만들고, 버튼을 스크립트에 연결합니다. 언리얼 UMG처럼 위젯 에셋을 만들고 어디에 띄울지는 컴포넌트에서 고릅니다.

## 1. UI Designer 열기

**UI Designer** 탭을 누르면 Scene 자리에 기기 틀 위의 게임 UI가 보입니다. 틀 비율은 16:9, 16:10, 21:9, 4:3, 휴대폰 세로·가로. 휠로 확대합니다.
위쪽 **화면** 칩: **새 화면**, **열기: …**, **선택한 캔버스를 .ui 파일로 저장**, **저장 (이 화면의 파일에 적용)**. `.ui`는 UI 프리팹이라 저장하면 쓰는 곳이 모두 바뀝니다.

<img src="../images/ui-designer.jpg" width="100%" alt="UI Designer 작업 공간: 왼쪽 팔레트, 가운데 캔버스, 오른쪽 Inspector">

## 2. 위젯 놓기

왼쪽 팔레트에서 끌어 놓거나 눌러 가운데에 놓습니다: Panel, Text, Image, Button, Progress Bar, Toggle, Slider, Input Field, Scroll View, Dropdown, **HBox / VBox / Grid**. 앵커 프리셋을 고르고 핸들로 크기를 바꿉니다. Image는 `slice`로 9-slice.

<img src="../images/ui-designer.jpg" width="100%" alt="캔버스에 Toggle 위젯을 놓고 크기 핸들이 보임">

## 3. 값 묶기와 버튼 연결

Inspector에서:
- `bind` = `Player.Health.current`, `bindFormat` = `HP {}` → 값이 바뀌면 글자가 따라 바뀜
- `onClick` / `onChanged` = `Player.Health.Revive`(컴포넌트 함수) 또는 `Menus:OnPlay`(그 물체의 C# 메서드·Lua 함수·Graph `Event.OnPlay`)

<img src="../../docs-media/readme/ui-designer.jpg" width="100%" alt="UI 디자이너에서 일시정지 메뉴 버튼을 고른 모습">

## 4. 화면 띄우고 닫기

`UIScreen` 컴포넌트(`screen`, `openOnStart`)로 플레이 시작 때 띄우거나, 코드에서 `UI.Open("MainMenu")`·`UI.Close("MainMenu")`·`UI.IsOpen(…)`(Graph는 `Api.UI.Open/Close`).
키보드·패드: 화살표·Tab·D-패드·왼쪽 스틱으로 포커스(노란 테두리)가 움직이고 Enter·Space·A로 누릅니다.

<img src="../../docs-media/readme/settings.jpg" width="100%" alt="플레이 중 열린 설정 메뉴">

## 더 알아보기

[UI 위젯 설계](../features/ui-widgets.md) · [첫 게임 만들기: 메뉴](03-first-game.md)

---

[← 문서 처음](../README.md) · [이전: Graph 비주얼 스크립팅](05-graph.md) · [다음: 시퀀서와 스플라인](07-sequencer-spline.md)
