# 3. 첫 게임 만들기

[← 문서 처음](../README.md) · [이전: 에디터 둘러보기](02-editor-tour.md) · [다음: 애니메이션](04-animation.md)

FPS 템플릿에 물체를 놓고, 스크립트를 붙이고, 메뉴 화면을 고치고, exe로 내보냅니다.

**준비:** [설치와 첫 프로젝트](01-install.md)에서 만든 1인칭 슈팅 프로젝트.

## 1. 물체 놓기

**GameObject** 메뉴(묶음별 하위 메뉴)나 Hierarchy의 **+** 로 물체를 만들고, **W/E/R** 로 옮기고 돌리고 크기를 바꿉니다. Project의 프리팹을 장면으로 끌어 놓아도 됩니다.
장면은 `Scenes/Main.scene` 한 파일(JSONL, 한 줄에 물체 하나)로 저장됩니다(**Ctrl+S**).

<img src="../images/editor.jpg" width="100%" alt="Level 작업 공간: 상자와 표적이 놓인 FPS 장면">

## 2. 스크립트 붙이기 — Lua 또는 C#

**Assets > 새 Lua 스크립트**(`NewBehaviour.lua`) 또는 **Assets > 새 C# 스크립트**(`NewBehaviour.cs`)를 만들고, 파일을 Hierarchy 줄·Scene 물체·Inspector에 끌어 놓으면 붙습니다(**Component > 컴포넌트 추가…** 도 됨).

FPS 템플릿에 들어 있는 실제 스크립트 일부입니다.

```lua
-- Assets/Game/Menus.lua: UI 버튼 onClick "Menus:OnResume"이 이 함수를 부릅니다
local M = Behaviour { rebinding = "" }
function M.OnResume(self) UI.Close("PauseMenu") end
```

```csharp
// Assets/Game/Target.cs: 총알에 맞으면 밀려나고 점수를 올립니다
using Bidulgi;
public class Target : Behaviour {
  [Edit, Range(1, 100)] int points = 1;
  [Auto] Rigidbody? body = null;
  public void Hit(Projectile bullet, Collision c) {
    body?.AddImpulse(c.normal * bullet.Impulse);
    ScoreKeeper.Add(points, gameObject.Name);
    Destroy(gameObject, after: 1.5f);
  }
}
```

C#은 고친 뒤 `dotnet build Game.csproj` 하면 에디터가 다시 읽습니다.

<img src="../images/console.jpg" width="100%" alt="Console 탭: 스크립트 로그와 오류가 여기에 나옵니다">

## 3. 스크립트 붙이기 — Graph

코드 대신 노드로 쓰려면 **Graph** 탭에서 그래프를 만들고, 물체에 **GraphBehaviour** 컴포넌트를 붙여 `graph`에 그 파일을 고릅니다. 자세한 건 [Graph 안내서](05-graph.md).

<img src="../images/graph-nodes.jpg" width="100%" alt="Update 이벤트가 Health.Damage를 부르고 식 노드가 값을 넣는 그래프">

## 4. 메뉴 화면 고치기

FPS 템플릿에는 `Assets/UI/MainMenu.ui`·`PauseMenu.ui`·`SaveMenu.ui`·`SettingsMenu.ui`와 그 버튼을 처리하는 `Assets/Game/Menus.lua`가 들어 있습니다. 버튼의 `onClick`이 `"Menus:OnResume"`이면 `Menus.lua`의 `M.OnResume`이 불립니다.
**UI Designer** 탭에서 열어 글자·위치를 고칩니다. 플레이 중 **P**(패드 Start)가 일시정지 메뉴입니다. 자세한 건 [UI 디자이너 안내서](06-ui-designer.md).

<img src="../../docs-media/readme/settings.jpg" width="100%" alt="UI 디자이너로 만든 설정 메뉴: 품질, 해상도, 키, 음량, 언어, 자막">

## 5. 플레이로 확인

**▶ 플레이**(Ctrl+P). 플레이 중에는 Scene 뷰에 노란 테두리가 생기고 게임 HUD가 보입니다. 정지하면 플레이 중에 바꾼 값은 되돌아갑니다.

<img src="../images/play.jpg" width="100%" alt="플레이 중: 노란 테두리, 점수, 탄약 HUD">

## 6. exe로 빌드

먼저 검사: **Build > 검사만** 또는

```text
> bdg build --check
[경고] 아이콘 · description.icon — 아이콘이 없어 비둘기 엔진 아이콘이 쓰입니다 → 1024 px 정사각형 PNG를 …
[경고] 스크립트 · C# 런타임 — 게임이 C# 스크립트를 씀: 플레이어 PC에 .NET 8 이상 런타임이 있어야 함 → …
검사 통과: 오류 0개, 경고 2개 → bdg build로 빌드하세요 (출력: …/MyGame/Builds/Windows-Development)
```

그다음 **Build > 빌드**(또는 위쪽 오른쪽 **빌드** 버튼, `bdg build`). 결과는 `Builds/Windows-<구성>/`에 `<게임>.exe`, `Content/game.bpak`, `build-report.txt`로 나오고, 진행 상황은 **Build Log** 탭에 보입니다. 배포용은 `bdg build --config Shipping --zip`.

<img src="../images/console.jpg" width="100%" alt="아래 패널: Console 옆의 Build Log 탭에 빌드 출력이 나옵니다">

## 더 알아보기

[빌드와 패키징](../features/build-and-packaging.md) · [쉬운 API](../features/easy-api.md) · [언어별 문법](../features/code-syntax.md)

---

[← 문서 처음](../README.md) · [이전: 에디터 둘러보기](02-editor-tour.md) · [다음: 애니메이션](04-animation.md)
