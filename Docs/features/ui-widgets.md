# UI 위젯 시스템

> **한눈에 보기** — 게임 UI는 `.ui` 위젯 에셋으로 만들고 **UI Designer** 작업 공간에서 배치합니다. 어디에 띄울지(화면·월드)는 컴포넌트에서 고릅니다.
>
> 따라 하기: [UI 디자이너 안내서](../guide/06-ui-designer.md)

| | |
|---|---|
| <img src="../images/ui-designer.jpg" alt="UI Designer 작업 공간"> | <img src="../../docs-media/readme/settings.jpg" alt="UI 디자이너로 만든 게임 설정 메뉴"> |


**언리얼 UMG 방식**의 위젯 에셋을 만들고, 어디에 띄울지는 컴포넌트에서 고릅니다.

## 위젯 에셋 (`.ui`)

```jsonc
// ui/hud.ui
{"v":1, "size":[1920,1080], "root":{"type":"Canvas", "children":[
  {"id":"hp", "type":"ProgressBar", "anchor":"top-left", "pos":[24,24], "size":[240,18],
   "style":"styles/bar_red", "bind":{"value":"@player.Health.hp", "max":"@player.Health.max"}},
  {"id":"ammo", "type":"Text", "anchor":"bottom-right", "pos":[-24,-24], "text":"{0} / 30", "bind":{"0":"@player.Gun.ammo"}},
  {"id":"PlayBtn", "type":"Button", "anchor":"center", "size":[240,64], "text":"@loc.play", "onClick":"Menu.Play"}
]}}
```

### 위젯 종류

| 분류 | 위젯 |
|---|---|
| 컨테이너 | Canvas(자유 배치), Panel, Flex(가로/세로), Grid, Scroll, Overlay |
| 표시 | Text, Image, ProgressBar, Spinner |
| 입력 | Button, Toggle, Slider, InputField, Dropdown |
| 재사용 | 다른 `.ui`를 자식으로 포함 (`"type":"ui/item_slot.ui"`) |

### 규칙

- 기본값은 저장하지 않음 (씬 형식과 같은 원칙)
- `anchor`: `top-left`, `center`, `stretch` 등 9+α 프리셋. 언리얼처럼 앵커 프리셋 격자로 선택
- 레이아웃은 앵커(자유 배치)와 Flexbox(Yoga) 둘 다
- 텍스트의 `@loc.키`는 현지화 테이블에서 찾음
- `bind`는 값이 바뀔 때만 갱신 (매 프레임 폴링 안 함)
- `onClick` 등 이벤트는 `"스크립트.메서드"`로 연결

## 띄우는 공간: Widget 컴포넌트

```jsonc
{"id":"hud",  "Widget":{"ui":"ui/hud.ui", "space":"Screen"}}
{"id":"sign", "pos":[3,2,5], "Widget":{"ui":"ui/shop.ui", "space":"World", "size":[1.6,0.9], "interactive":true}}
{"id":"ammo", "parent":"@player", "Widget":{"ui":"ui/ammo.ui", "space":"Camera", "distance":1.2}}
{"id":"tag",  "parent":"@g1", "pos":[0,1.6,0], "Widget":{"ui":"ui/hpbar.ui", "space":"World", "billboard":true}}
```

| space | 용도 | 동작 |
|---|---|---|
| `Screen` | HUD, 메뉴 | 화면 위 오버레이. 해상도에 맞게 스케일 |
| `Camera` | VR HUD, 깊이감 있는 UI | 카메라 앞 일정 거리에 고정, 3D 렌더링 |
| `World` | 간판, 키패드, 게임 속 모니터 | 월드에 놓인 판. `interactive`면 레이캐스트로 클릭 |
| `World` + `billboard` | 이름표, 체력바 | 항상 카메라를 향함. 거리에 따라 크기 유지 옵션 |

## 렌더링

- SDF 폰트 (어떤 크기에서도 선명), 한글 포함 동적 글리프 아틀라스
- 9-slice 이미지, 둥근 모서리, 그림자
- 같은 텍스처를 쓰는 위젯은 한 번에 배칭
- World/Camera 위젯은 렌더 텍스처 또는 직접 메시로 그림 (위젯 수에 따라 자동 선택)

## 구현 현황 — 런타임 게임 UI (7-3 런타임, 2026-11-25)

디자이너·`.ui` 에셋 전에 **게임이 쓰는 화면 UI**부터: 장면 파일에 들어가는 컴포넌트 두 개와 C# 쉬운 API. 에디터의 Game 뷰와 빌드한 게임에서 똑같이 그려집니다(`Engine/GameUI/`).

```jsonl
{"id":"hud","name":"HUD","UICanvas":{}}
{"id":"ui_score","name":"score","parent":"hud","UIElement":{"kind":"Text","anchor":"TopLeft","position":[40,28],"size":[460,70],"text":"점수 0","fontSize":48,"align":"Left","color":[0,0,0,0.35]}}
{"id":"ui_help","name":"help","parent":"hud","UIElement":{"kind":"Button","anchor":"TopRight","position":[-40,116],"size":[220,64],"text":"도움말 ?"}}
```

| 컴포넌트 | 필드 |
|---|---|
| **UICanvas** | `referenceSize`(배치 기준 크기, 기본 1920×1080), `matchHeight`(0 = 화면 너비, 1 = 높이에 맞춰 배율; 유니티 Canvas Scaler), `order`(높을수록 위), `visible` |
| **UIElement** | `kind`(Panel·Text·Image·Button·ProgressBar), `anchor`(TopLeft·Top·TopRight·Left·Center·Right·BottomLeft·Bottom·BottomRight·Stretch), `position`(앵커에서의 거리, +y 아래; Stretch는 왼쪽·위 여백), `size`(Stretch는 오른쪽·아래 여백), `text`·`fontSize`·`align`·`textColor`, `color`(배경·이미지 색), `fillColor`·`value`(진행 막대 0..1), `image`(Assets 기준 PNG·JPG), `cornerRadius`, `visible`, `interactable`, `clicks`(읽기 전용: 플레이 중 클릭 수) |

- 앵커 점에 요소의 같은 점이 붙습니다(TopRight 요소는 오른쪽 위 모서리가 화면 오른쪽 위에서 `position`만큼). 자식 요소는 부모 요소의 사각형 안에 배치, 보이지 않는 요소는 자식과 함께 빠집니다.
- 글자는 엔진의 SDF 글꼴(Pretendard, 한글 포함). `bdg build`가 `Fonts/Pretendard-Regular.otf`와 OFL 라이선스를 게임 폴더에 넣고 고지문에 적습니다.
- 버튼: 플레이 중 Game 뷰가 입력을 가질 때(빌드한 게임은 늘) 마우스를 올리면 밝게, 누르면 어둡게, **같은 버튼 위에서 누르고 떼면 클릭**(`clicks` + 1, 로그 `ui: <이름> clicked`). 위에 있는 캔버스가 먼저 받음.
- 에디터 Game 뷰는 플레이하지 않을 때도 UI를 그려서 배치를 바로 봄.

C# (`Scripting/Bidulgi.Scripting/UI.cs`, 4-4c 쉬운 API와 같은 방식 — 오브젝트 이름으로 찾고, 없으면 경고 + 아무것도 안 하는 대역):

```csharp
UI.Text("score").text = $"점수 {score}";
UI.Bar("health").value = hp / 100f;
if (UI.Button("restart").clicked) Restart();      // 클릭 한 번에 한 번 true
UI.Button("help").OnClick(ToggleHelp);             // 이 Behaviour가 도는 동안 클릭마다 (끄면 같이 취소)
UI.Image("crosshair").visible = aiming;   UI.Panel("pause").visible = paused;
```

Lua (`UI.Button` 등은 같은 이름으로, 값은 속성처럼 읽고 쓴다):

```lua
if UI.Button("restart").clicked then Restart() end -- 클릭 한 번에 한 번 true (읽으면 가져간다)
if UI.Button("left").down then moveLeft() end      -- 누르고 있는 동안 true (held도 같다), hovered: 마우스가 올라와 있음
UI.Text("score").text = "점수 " .. score
UI.Image("crosshair").visible = aiming
```

템플릿: FPS는 점수(왼쪽 위)·탄약·무기 이름(오른쪽 아래)·조준점·라운드 끝 메시지, 2D 플랫포머는 동전·시간·도움말 버튼(패널 켜고 끔)·골 메시지 — 로그 전용이던 점수를 바꿈.

검사: 단위 테스트(앵커·Stretch·중첩·배율·숨김·캔버스 순서·클릭/밖에서 떼기/비활성), `BDG_FPS_TEST`의 `hud=1`(점수 글자 "점수 0" → "점수 1"을 API로 읽고 화면 픽셀도 바뀜), `BDG_PLATFORMER_TEST`의 `button=1`(주입한 클릭 → C# OnClick → 도움말 패널 보임)·`hud=1`, 빌드한 게임 로그 `ui elements 5` / `3`(CI).

**남은 것**: UI 디자이너와 `.ui` 에셋·바인딩(`bind`), Flex/Grid 레이아웃, 9-slice, Toggle·Slider·InputField·Scroll, 키보드·패드로 버튼 고르기, 월드·카메라 공간 위젯, 현지화 키(`@loc`).

## 꾸미기: `UILook` (GUI-1)

UIElement가 있는 오브젝트에 **UILook** 컴포넌트를 더하면(Details > 컴포넌트 추가 > UI) 코드와 그림 없이 모양을 바꿉니다. 기본값은 UILook이 없을 때와 같은 그림이라, 필요한 값만 켜면 됩니다. Details, UI Designer, Lua, C#, 그래프에서 모두 바꿀 수 있습니다.

| 묶음 | 필드 | 내용 |
|---|---|---|
| 상자 | `gradient` · `gradientColor` · `gradientAngle` | 배경색에서 두 번째 색으로. 0 = 왼쪽→오른쪽, 90 = 위→아래 |
| | `outlineWidth` · `outlineColor` | 가장자리 안쪽의 선 |
| | `shadowColor`(alpha 0 = 없음) · `shadowOffset` · `shadowBlur` | 부드러운 그림자(상자 안쪽은 도려내서 반투명 상자가 깨끗함) |
| | `corners` | 왼쪽 위·오른쪽 위·오른쪽 아래·왼쪽 아래 둥글기. -1 = 요소의 `cornerRadius` |
| 글자 | `font` | Assets 기준 `.ttf` / `.otf`. 그 글꼴에 없는 글자(한글 등)는 엔진 글꼴로 |
| | `textWeight` | 굵은 글자(글자를 사방으로 키움, 16px 이하에서는 0, 클수록 더 굵게까지) |
| | `textOutlineWidth` · `textOutlineColor` | 글자 외곽선(작은 글자에서 뭉개지지 않게 글자 크기의 6%까지) |
| | `textShadowColor` · `textShadowOffset` · `textShadowBlur` | 글자 그림자 |
| | `textGradient` · `textGradientColor` · `textGradientAngle` | 글자 두 색 |
| 손잡이·체크 상자 | `knobColor` · `knobCorner`(-1 = 둥근 손잡이, 0 = 네모) · `knobOutlineWidth` · `knobOutlineColor` | 슬라이더 손잡이·트랙과 토글 상자. 기본값은 원래 모습 |
| 채움 (진행 막대) | `fillShape` | `Right`(기본)·`Left`·`Up`·`Down`·`Radial`(원형 게이지) |
| | `fillImage` | 채워진 부분에 그릴 그림(늘리지 않고 잘라서). 요소의 `image`는 빈 바 |
| | `fillGradient` · `fillGradientColor` · `fillGradientAngle` | 채움 두 색 (찬 만큼 드러남) |
| | `fillPadding` | 테두리와 채움 사이. -1 = 기본 |
| | `arcStart` · `arcSweep` · `thickness` · `roundCaps` | 원형: 시작 각(12시에서 시계 방향), 다 찼을 때 도는 각(음수 = 반대), 고리 두께(0 = 꽉 찬 원), 둥근 끝 |

```jsonl
{"id":"hp","name":"health","parent":"hud","UIElement":{"kind":"ProgressBar","position":[48,90],"size":[460,36],"fillColor":[0.95,0.25,0.3,1],"cornerRadius":18},
 "UILook":{"outlineWidth":3,"outlineColor":[1,1,1,0.85],"shadowColor":[0,0,0,0.55],"fillGradient":true,"fillGradientColor":[1,0.72,0.2,1],"fillPadding":5}}
```

```lua
Game.Find("combo"):Get("UILook").textOutlineWidth = 8
```

검사: `BDG_UILOOK_TEST`(속성마다 켠 그림과 끈 그림의 픽셀, 기본값 UILook = 없는 것).

## 움직임: `UIMotion` (GUI-2)

UIElement 오브젝트에 **UIMotion**을 더하면 코드 없이 움직입니다. 플레이 중(과 UI Designer 미리보기)에만 움직이고, 편집 중에는 다 나타난 모습으로 보입니다. 시간은 고정 길이라 프레임 속도가 달라도 같은 때에 끝납니다.

| 묶음 | 필드 | 내용 |
|---|---|---|
| 상태 색 | `hoverColor`·`pressedColor`·`selectedColor`·`disabledColor` | 배경색을 바꿈. alpha 0 = 원래 모습(버튼의 기본 밝게·어둡게) |
| 상태 크기 | `hoverScale`·`pressedScale`·`selectedScale`, `stateTime` | 선택 = 키보드·패드 초점. 커져도 누르는 영역은 그대로 |
| 나타남·사라짐 | `appear`·`disappear` | `None`·`Fade`·`FromLeft`·`FromRight`·`FromTop`·`FromBottom`·`Pop`. 사라짐은 `visible = false`나 `UI.Close`(다 움직인 뒤에 지움) |
| | `duration`·`delay`·`distance`·`ease` | `delay`를 조금씩 늘리면 버튼이 차례로 들어옴. `ease` = `Out`·`InOut`·`Back`(살짝 넘침)·`Linear` |
| 값 | `valueTime` | 진행 막대가 새 값까지 가는 시간 |
| | `ghost`·`ghostColor`·`ghostDelay`·`ghostTime` | 깎인 만큼 잠깐 남았다가 줄어드는 잔상 |
| 시간 | `unscaledTime`(기본 켬) | 게임이 멈추거나 느려져도 메뉴는 그대로 움직임. 끄면 게임 시간을 따름 |

검사: `BDG_UIMOTION_TEST`(시간을 정해 그린 픽셀, 30 fps와 240 fps가 같은 그림), 닫히는 화면은 단위 테스트.

## 스타일: `.uistyle` (GUI-3)

한 화면의 모양을 파일 하나로 맞춥니다. **Canvas나 바깥 패널에 UILook을 붙이고 `style`만 고르면** 그 안의 모든 요소가 씁니다(안쪽 요소가 다른 `style`을 고르면 그쪽). `style` 값은 `clean`(깔끔함)·`action`(액션)·`pixel`(픽셀) 또는 Assets 기준 `.uistyle` 파일 경로입니다.

```jsonc
// Assets/UIStyles/game.uistyle  — 주석과 끝 쉼표 허용. 저장하면 바로 반영
{
  "*":      { "UILook":    { "textShadowColor": [0,0,0,0.5] } },          // 모든 요소
  "Button": { "UIElement": { "color": [0.2,0.44,0.94,1], "cornerRadius": 12 },
              "UIMotion":  { "hoverScale": 1.05 } },                      // 종류별
  "title":  { "UIElement": { "fontSize": 72 } }                           // UILook.styleClass = "title"
}
```

- 구역: `"*"` → 종류(`Panel`·`Text`·`Button`·`ProgressBar`…) → 클래스 이름 순으로 덮어씁니다. 값은 `UIElement`·`UILook`·`UIMotion` 아래에 필드 이름 그대로.
- **요소에서 고친 값(기본값이 아닌 값)이 우선**입니다. 기본값으로 되돌리면 다시 스타일을 따릅니다.
- `kind`·`text`·`value`·`bind`·`onClick`·`visible`처럼 요소 자체를 정하는 값은 스타일에 넣을 수 없습니다(경고).
- 내장 3종에는 `title`·`danger`(액션은 `combo`도) 클래스가 있습니다. 내장을 고치려면 `Engine/GameUI/UIStyle.cpp`의 글을 복사해 파일로 두고 그 경로를 고르거나, 프로젝트 Assets에 같은 이름(`action.uistyle`)으로 둡니다.
- 스타일로 준 `disappear`도 `UI.Close`가 다 움직일 때까지 기다립니다.

검사: `BDG_UISTYLE_TEST`(상속, 종류·클래스, 요소 값 우선, 핫 리로드, 내장 3종).

## 기본 위젯: 배치와 표시 (GUI-6)

UI Designer 팔레트에서 끌어다 놓습니다. 모두 마우스·터치와 키보드·게임패드(방향키·A)로 조작됩니다.

| 위젯 (`kind` / 팔레트) | 쓰는 법 |
|---|---|
| `WrapBox` · `Overlay` | `layout: "Wrap"`(자리가 없으면 다음 줄) · `"Overlay"`(자식을 모두 겹쳐 꽉 채움) |
| `Separator` · `Spacer` | 긴 쪽 방향의 선 · 배치 안의 빈 자리 |
| `Throbber` · `Spinner` | 로딩 표시(점 세 개 · 도는 고리), 색은 `fillColor` 또는 `color` |
| `Gauge` | 원형 게이지 (ProgressBar + `UILook.fillShape: "Radial"`) |
| `RichText` | `<color=#ffcc33>…</color>`, `<b>…</b>`, `<icon=Assets 경로>`, `<br>`; 폭에 맞춰 줄 바꿈 |
| `Switcher` | 자식 페이지 중 `value`번째만 보임 |
| `Tabs` | `options`의 이름이 탭, `value` = 고른 탭, 자식 = 페이지. 좌우 키로 넘김 |
| `Expander` | 머리줄(`text`)을 누르면 자식을 접고 폄 (`value` 1/0) |
| `Split` | 자식 둘을 나눠 놓고 가운데 선을 끌어 비율(`value`) 바꿈. `layout: "Vertical"`이면 위아래 |
| `ScrollBar` | `value` 0..1, 손잡이 크기 `UIRange.page`. ScrollView는 막대를 끌거나 내용을 끌어(터치) 굴림 |
| `SizeBox` · `ScaleBox` · `SafeZone` · `Mask` | Panel + **UIFit**: `minSize`·`maxSize`·`aspect`(비율 유지), `scaleContent`+`designSize`(통째로 확대·축소), `safeArea`(노치 피하기), `mask`(모서리 모양대로 자식을 자름) |

검사: `BDG_UIWIDGETS_TEST`.

### 입력 위젯

| 위젯 (`kind` / 팔레트) | 쓰는 법 |
|---|---|
| `SpinBox` | `value`가 숫자, `UIRange.min`·`max`·`step`. -/+를 누르고 있으면 반복, 좌우 키 |
| `RangeSlider` | 위 끝 = `value`, 아래 끝 = `UIRange.low`. 가까운 손잡이를 끌고, A/Enter로 손잡이를 바꿔 좌우 키 |
| `TextArea` | 여러 줄 입력(Enter = 줄 바꿈, 폭에 맞춰 넘김) |
| `RadioGroup` | `options` 중 하나(`value`). `layout: "Horizontal"`이면 버튼 줄 |
| `Selector` | `< 선택 >` (설정 메뉴용), 좌우 키 |
| `RepeatButton` · `HoldButton` | Button + **UIPress**: `repeatRate`·`repeatDelay`(누르는 동안 반복), `holdTime`(길게 눌러 확인) |
| `KeyBind` | `text` = 입력 액션 이름. 누르면 다음에 누른 키·마우스·패드 버튼으로 바꿈(Escape 취소, 저장은 게임 설정) |
| `Joystick` | 화면 조이스틱: 패드 왼쪽 스틱처럼 동작(`options: "right"`면 오른쪽). 터치는 손가락 하나만 받음 |

검사: `BDG_UIINPUT_TEST`.

### 목록과 창

| 위젯 (`kind` / 팔레트) | 쓰는 법 |
|---|---|
| `ListView` · `TileView` · `TreeView` | **UIList**.`items`(한 줄에 하나, 트리는 앞의 탭으로 단계), `itemHeight`·`tileWidth`. `value` = 고른 줄. 보이는 줄만 만들어 1만 줄도 가볍고, 휠·끌기·방향키로 굴림. 트리는 삼각형이나 좌우 키로 접음 |
| `Menu` | 누르면 `options` 목록, 고르면 `value`·클릭 |
| `Dialog` | `text` + `options` 버튼. 떠 있는 동안 뒤는 눌리지 않음. 고르면 `value`에 번호, Escape·패드 B는 -1, 그리고 숨음 |
| `HintBar` (`Hints`) | `options: "A:선택|B:뒤로"` 버튼 안내 |
| `Tooltip` | 아무 요소에 **UIHint**: `tooltip`, `delay` |
| `BlurPanel` | `UILook.backgroundBlur`: 상자 뒤의 게임 화면을 흐리게(게임 화면만, 아래 UI는 아님) |
| `View3D` | UI 안의 3D 모습(캐릭터 미리 보기): `text` = 카메라 오브젝트 이름. 미리 보기 카메라는 계층에서 게임 카메라 **뒤에** 두세요(첫 카메라가 게임 화면). 그 카메라가 보는 장면을 한 번 더 그리므로, 미리 볼 캐릭터는 멀리 떨어진 곳에 둡니다 |
| 화면 쌓기 | `UICanvas.closeOnBack`: Escape·패드 B로 닫히고, 가장 위의 메뉴만 입력을 받음 |

검사: `BDG_UILISTS_TEST`(1만 줄 목록의 한 프레임 입력+배치+그리기 CPU 시간을 로그 `uilists time`으로 남김).

## 완성품 (GUI-4)

UI Designer 팔레트 아래쪽에서 끌어다 놓습니다. 그림 파일 없이 만들었고 `action` 스타일을 씁니다(화면 캔버스의 `UILook.style`만 바꾸면 전체가 바뀝니다). 놓은 뒤에는 보통 요소라 글자·위치·색을 마음대로 고칩니다.

| 완성품 | 내용 | 스크립트에서 |
|---|---|---|
| `HealthBar` | 체력(잔상·흔들림)과 기력 | `UI.Bar("health").value = hp / maxHp` |
| `BossBar` | 위에서 내려오는 보스 이름과 체력 | `UI.Panel("boss").visible = true`, `UI.Bar("bossHealth")`, `UI.Text("bossName")` |
| `Combo` | 바뀔 때마다 통 튀는 콤보 글자 | `UI.Text("combo").text = n .. " HIT"` |
| `TitleScreen` | 제목, 시작·설정·끝내기 | 버튼에 이미 동작이 있음 |
| `PauseMenu` | 이어 하기·설정·타이틀로, 게임이 멈춤. 처음에는 숨김 | HUD 캔버스의 `backOpens: "PauseMenu"`면 Escape·패드 B로 열림 |
| `SettingsScreen` | 소리 4종, 화질·창 모드·수직 동기·UI 크기, 키 바꾸기. **플레이어 설정에 바로 연결·저장** | `show:SettingsScreen` |
| `Inventory` | 타일 목록 | `UI.List("items").items`, `.index` |
| `Dialogue` | 누를 때마다 다음 말, 마지막 뒤에 닫힘 | `UIList.items`(한 줄 = 한 마디), `UI.Text("speaker")` |
| `Result` | 승리·점수·시간이 차례로 들어옴 | `UI.Text("resultScore")` |

### 코드 없이 잇기

- `onClick`에 쓰는 내장 동작: `show:이름` · `hide:이름`(요소나 캔버스) · `open:화면` · `close:화면` · `quit`. `;`로 여러 개.
- `bind: "settings:audio.master"`: 플레이어 설정과 양방향(슬라이더·토글·선택). 바꾸면 바로 적용·저장.
- `UICanvas.pausesGame`: 떠 있는 동안 게임(스크립트·물리·애니메이션)이 멈추고 UI와 소리만 돎.
- `UICanvas.backOpens`: 메뉴가 없을 때 Escape·패드 B로 그 캔버스를 띄움.
- `UIMotion.bump`(글자·값이 바뀌면 통 튐), `shake`(값이 줄면 흔들림).

검사: `BDG_UIPARTS_TEST`(9종을 마우스·패드로 끝까지, 1280x720·1920x1080·세로에서 잘림 없음), `BDG_UIPAUSE_TEST`(일시 정지 중 물리·C#·Lua가 멈추고 뒤에 다시 돎).

**확인하지 못한 것:** 실제 게임패드와 터치 기기에서는 시험하지 않았습니다. 패드·터치 검사는 모두 입력을 코드로 만들어 넣은 것입니다.

## 템플릿 적용과 화면 가장자리 (GUI-7)

- `pixelhop` = `pixel` 스타일(점수·최고 점수 판, 일시 정지 버튼, 일시 정지·설정 창), `thirdperson` = `action` 스타일(HUD, 일시 정지·저장·설정 창). 만드는 곳은 `tools/gen_pixelhop.py`·`tools/gen_menus.py`.
- `platformer2d` = `pixel`, `fps` = `clean`(HUD·처음 화면·메뉴), `arena` = `action`, `webrunner` = `clean`.
- 설정 화면(완성품·메뉴의 화면 탭)에 광선 그림자·반사·간접광이 있고, `Settings.IsSupported`가 false인 PC에서는 회색입니다. `bind: "settings:…"`로 묶은 위젯은 자동으로 회색이 됩니다.
- 해상도 목록(`Settings.Resolutions()`)은 지금 화면 크기가 맨 앞입니다.
- `.ui` 화면은 장면에서 이름으로 여는 것이라 `bdg build`가 항상 패키지에 넣습니다.
- 노치·둥근 모서리: HUD를 `UIFit.safeArea` 안에 둡니다. 웹은 브라우저의 `env(safe-area-inset-*)`를 읽고, PC는 0입니다. 시험할 때는 `BDG_SAFE_AREA="왼,위,오른,아래"`(픽셀).
- 넓은 창(저장·설정)은 `matchHeight: 0.25`라 세로 화면에서도 잘리지 않습니다(글자는 작아집니다).
- 웹 확인은 C#을 쓰지 않는 `pixelhop`으로 했습니다(C# 템플릿은 웹 빌드 불가). 실제 노치 기기·휴대폰 브라우저에서는 확인하지 못했습니다.

## UI Designer 워크스페이스

```
┌ Palette ──┬──────────── Canvas (1920×1080 ▾) ────────────┬ Details ─────┐
│ Canvas    │                                              │ Anchor [격자] │
│ Panel     │   ▭ 체력바                                    │ Pos  24  24  │
│ Flex      │                                              │ Size 240 18  │
│ Text      │            [ PLAY ]                          │ Style        │
│ Button    │                                              │ Bind         │
│ Image     │                                ammo 12 / 30  │              │
├ Tree ─────┤                                              │ [Text 탭]    │
│ Canvas    │                                              │              │
│  hp       ├──────────────────────────────────────────────┤              │
│  ammo     │ Timeline: menu_open.anim  ◆────◆──◆          │              │
└───────────┴──────────────────────────────────────────────┴──────────────┘
```

- 팔레트에서 끌어 놓기, 캔버스에서 드래그로 이동·크기 조절
- 해상도 프리셋: 1920×1080, 폰 세로, 태블릿, 사용자 지정
- 아래 타임라인으로 위젯 애니메이션 → [animation](animation.md)
- Text 탭에서 `.ui` 파일 실시간 확인

## 명령 예시

```
bdg ui add ui/hud.ui score --type Text --anchor top-right --pos -24,24 --text "0"
bdg ui set ui/hud.ui hp.size=300,20
```

## UI 자동 점검 (2026-11-20 채택)

UI Designer에서 저장할 때(그리고 `bdg validate`에서) 위젯을 검사하고, 문제를 캔버스 위에 표시합니다.

| 검사 | 기준 (프로젝트 설정에서 조정) | 표시 |
|---|---|---|
| 글자 대비 | 배경 대비 4.5:1 이상 (큰 글자 3:1) | 대비 부족 글자에 노란 테두리 |
| 최소 글자 크기 | 기준 해상도에서 플랫폼별 최소 크기 (모바일은 더 크게) | 크기와 권장값 |
| 터치 영역 | 모바일 대상이면 버튼 등 입력 위젯 최소 크기 확보 | 영역이 작은 위젯 강조 |
| 번역문 넘침 | 등록된 언어 중 **가장 긴 번역문**으로 미리 채워 넘치거나 잘리는지 | 잘리는 위젯과 해당 언어 |
| 겹침 | 입력 위젯끼리 겹쳐 클릭이 가로막히는지 | 겹친 영역 |
| 안전 영역 | 노치·둥근 모서리 영역에 중요한 요소가 있는지 | 안전 영역 밖 요소 |

- 결과는 경고이고 저장을 막지 않습니다. 빌드에서 실패로 다룰지는 프로젝트 설정에서 고릅니다.
- 텍스트 결과: `bdg validate ui/hud.ui` → `ui/hud.ui ammo: 글자 대비 2.9:1 (기준 4.5:1) → 색을 #FFFFFF로 바꾸거나 그림자 추가`
- 미리보기 언어 전환: Designer 상단에서 언어를 바꾸거나 "가장 긴 번역" 모드로 볼 수 있습니다.

## 화면 파일, 바인딩, 이벤트, 키보드·패드 이동 (7-3, 2026-12)

게임 메뉴와 HUD를 코드 없이 만듭니다(언리얼 UMG처럼). **UI 디자이너** 탭에서 만들고, 코드·Lua·그래프가 이름으로 부릅니다.

- **`.ui` 파일**은 UI 프리팹입니다(캔버스 + UIElement 물체, 한 줄에 하나). 디자이너 위쪽 `화면` 칩: `새 화면`(빈 캔버스), `열기: …`(프로젝트의 .ui), `선택한 캔버스를 .ui 파일로 저장`, `저장 (이 화면의 파일에 적용)`. 열린 화면은 장면 안의 인스턴스라 Undo·Hierarchy·Inspector가 그대로 쓰이고, 저장하면 그 화면을 쓰는 곳 모두가 따라옵니다.
- **팔레트**: Panel, Text, Image, Button, Progress Bar, Toggle, Slider, Input Field, Scroll View, Dropdown, 그리고 레이아웃 상자 **HBox / VBox / Grid**(자식을 줄·칸으로 배치). 앵커 프리셋, 핸들 크기 조절, 화면 크기(기기 프리셋) 미리보기는 기존 그대로입니다. 9-slice는 Image의 `slice`.
- **열고 닫기**: `UIScreen` 컴포넌트(`screen`, `openOnStart`)가 플레이 시작에 열고, `UI.Open("MainMenu")` / `UI.Close("MainMenu")` / `UI.IsOpen(...)`가 C#, Lua, Graph(`Api.UI.Open/Close`)에서 같은 이름으로 열고 닫습니다.
- **바인딩**: Details(Inspector)의 `bind`에 `Player.Health.current`(물체.컴포넌트.필드). Text는 값을 보이고(`bindFormat` `HP {}`), ProgressBar·Slider는 0..1(`bindMax`로 나눔), Toggle은 bool, InputField는 글자. 매 프레임 따라갑니다.
- **이벤트**: `onClick`, `onChanged`에 `Player.Health.Revive`(그 컴포넌트의 함수; onChanged는 새 값을 인자로) 또는 `Menus:OnPlay`(그 물체의 C#·Lua·Graph 동작에게 이벤트: C# 메서드, Lua 함수, Graph `Event.OnPlay`).
- **키보드·패드 이동**: 방향키·Tab·D-패드·왼쪽 스틱으로 포커스 이동(가까운 컨트롤), Enter·Space·A로 누름, 포커스된 슬라이더는 좌우로 값 변경. 포커스는 노란 테두리, `navigable`로 끌 수 있습니다.
- **FPS 템플릿**에 `Assets/UI/MainMenu.ui`, `PauseMenu.ui`와 `Assets/Game/Menus.lua`가 들어 있습니다(P / Start = 일시정지 메뉴).

## 게임 기본 기능: 설정, 키 바꾸기, 저장 슬롯, 자막 (1.0)

출시하는 게임에 늘 필요한 것들입니다. 메뉴는 UI 디자이너로 만든 `.ui` 파일이라 코드 없이 고칠 수 있고, FPS·3인칭 템플릿의 일시정지 메뉴(P / Start)에 들어 있습니다(`tools/gen_menus.py`가 만들고, 그 뒤로는 디자이너에서 자유롭게 고침).

- **설정 메뉴**(`SettingsMenu.ui`): 그래픽(화질 단계, 해상도, 화면 모드, 수직 동기화, 프레임 제한), 오디오(전체·음악·효과음·음성 = 오디오 믹서 그룹), 조작(키·패드 바꾸기, 마우스 감도, 위아래 반전), 언어, 접근성(자막 크기, 색약 필터, 화면 글자 크기).
- **저장 위치**: 사용자마다·게임마다 `%APPDATA%/<회사>/<게임>/Settings/settings.json`(`BDG_SETTINGS_DIR`로 바꿈). 게임이 시작할 때 읽어 적용하고(에디터 Play도), 망가진 파일이면 기본값으로 시작합니다.
- **키 바꾸기**: 버튼 액션(`Input/Actions.jsonl`의 button)의 키를 바꾸면 프로젝트의 원래 키 위에 덮어씁니다(`controls.bindings`). 다음에 누른 키·마우스 버튼·패드 버튼이 새 키가 되고(Esc는 취소), 다른 액션이 이미 쓰는 키면 그 이름을 알려 줍니다(`rebind.commit`의 `conflicts`).
- **API** (C#, Lua, Graph 같은 이름): `Settings.Get / Set / Apply / Save / Reset / Resolutions / Choices`, 키 바꾸기 `Settings.Rebind / RebindState / RebindCommit / Keys / ResetKeys`, `Subtitle.Show / Hide`, `Game.Quit()`(빌드된 게임은 닫히고 에디터는 Play를 멈춤). Lua에는 C#과 같은 `Save`(Set / Get / Write / WriteAs / Load / Exists / Delete / Slots / Info)도 있습니다. Graph: `Api.Settings.*`, `Api.Subtitle.*`, `Api.Game.Quit`.
- **저장 슬롯 메뉴**(`SaveMenu.ui`): 슬롯 5개의 목록(저장 시각), 저장·불러오기·삭제. 템플릿은 플레이어 위치를 저장하니 `Menus.lua`에서 자기 게임의 값으로 바꾸면 됩니다(`Save.Set / Get`).
- **자막**: `SubtitleText` 컴포넌트를 Text 요소에 붙이면 `Show(text, seconds)`(Callable: 시퀀서의 호출 트랙, 애니메이션 이벤트, 오디오 스크립트가 부름)로 한 줄을 시간 동안 보이고, 크기는 플레이어의 자막 크기 설정을 따릅니다. `Subtitle.Show("대사", 3)`는 모든 SubtitleText에 보냅니다.
- 색약 필터와 언어는 값을 저장해 두며, 게임이 `Settings.Get("access.colorBlind")` / `("language")`로 읽어 씁니다.

