# OnGUI (GUI-5): 코드로 그리는 디버그 화면

> **한눈에 보기**: 스크립트의 `OnGUI`에서 `GUI.Button` 같은 함수를 부르면 게임 화면 위에 창과 컨트롤이 뜹니다. 값 보기, 치트 버튼, 조절 손잡이용입니다. 모양은 하나이고 연출은 없습니다. 게임 화면에 써도 막지 않습니다.

## 예

```lua
function M.OnGUI(self)
  GUI.Window("hero", "Hero", 20, 20, 260, function()
    GUI.Label("hp " .. self.hp)
    if GUI.Button("Heal") then self.hp = 100 end
    self.speed = GUI.Slider("speed", self.speed, 0, 10)
    self.god = GUI.Toggle("god mode", self.god)
  end, { debug = true })
end
```

```csharp
void OnGUI() {
  GUI.Window("hero", "Hero", 20, 20, () => {
    GUI.Label($"hp {hp}");
    if (GUI.Button("Heal")) hp = 100;
    speed = GUI.Slider("speed", speed, 0, 10);
  }, debug: true);
}
```

Play 중에 매 프레임, 모든 `Update` 뒤에 불립니다. 컨트롤은 부른 순서대로 위에서 아래로 놓입니다.

## 함수

| 함수 | 돌려주는 값 |
|---|---|
| `Window(key, title, x, y, width, fn)` | 제목을 끌어 옮기고 `-`로 접는 창. x, y는 처음 위치 |
| `Label(text)` | — (`\n`으로 여러 줄) |
| `Button(label)` | 눌렀다 뗀 다음 프레임에 `true` 한 번 |
| `RepeatButton(label)` | 누르고 있는 동안 `true` |
| `Toggle(label, value)` | 새 값 |
| `Slider(label, value, min, max)` | 새 값 |
| `TextField(key, text)`, `TextArea(key, text, lines)` | 새 글 (커서는 끝에만) |
| `Toolbar(key, selected, items)`, `SelectionGrid(key, selected, items, columns)` | 고른 번호 (Lua는 1부터, C#은 0부터) |
| `ProgressBar(fraction, label)` | — (0~1) |
| `Image(asset, width, height)` | — |
| `Horizontal(fn)`, `Vertical(fn)`, `Scroll(key, height, fn)` | 가로·세로·스크롤 묶음 |
| `Space(pixels)` | — |

- **직접 위치 지정**: Lua는 옵션 `{ rect = { x, y, w, h } }`, C#은 `at: new GUI.Rect(x, y, w, h)`.
- **같은 이름**: 같은 창에 같은 글자의 버튼이 여러 개면 부른 순서로 구분합니다. 목록이 바뀔 수 있으면 `key`를 주세요(Lua `{ key = "del" .. id }`, C# `key:`).
- **debug 창**: `debug = true`(C# `debug: true`)인 창은 Shipping 구성으로 빌드한 게임에서 빠집니다(`bdg build --config Shipping`). Development·Debug 빌드와 에디터에는 나옵니다.

## 동작

- **한 프레임 늦음**: 호출은 목록에 쌓였다가 객체마다 한 번에 엔진으로 갑니다. 누른 결과는 다음 프레임의 호출이 돌려받습니다.
- **입력**: 창 위에서 시작한 누르기는 게임의 입력(액션)과 게임 UI에 가지 않습니다. 글자 칸에 쓰는 동안 키보드도 가지 않습니다.
- **터치**: 터치는 마우스처럼 동작합니다.
- **게임패드**: Back(보기) 버튼을 누르면 창 안으로 들어갑니다(주황 테두리). 방향키로 옮기고 A로 누르며, 좌우로 슬라이더와 도구 막대를 바꿉니다. 다시 Back을 누르면 나옵니다. 그동안 게임은 패드를 받지 않습니다.
- **크기**: 화면 높이가 720보다 크면 그 비율로 커집니다.

## 한계

- 1.0의 디버그 용도라 색·글꼴 바꾸기, 창 크기 조절, 글 가운데의 커서 이동은 없습니다.
- 그래프(Visual Script)용 노드는 없습니다. Lua와 C#만 됩니다.
- 화면보다 긴 창은 잘립니다. `Scroll`을 쓰세요.

## 예제와 검사

- `Samples/EnemyAI`의 `Enemy.lua`: 적이 무엇을 하는지 보는 디버그 창.
- 단위 테스트 `Tests/OnGuiTests.cpp`, 에디터 검사 `BDG_ONGUI_TEST=1`(tools/ci 그룹 game).
