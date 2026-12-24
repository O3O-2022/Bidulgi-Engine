# 스플라인 도구 (길·울타리·레일·카메라 경로)

> **한눈에 보기** — 곡선을 그리고, 그 곡선을 따라 길을 깔고(SplineMesh), 물체를 뿌리고(SplineScatter), 움직입니다(SplineFollower). Scene 뷰의 **Spline 도구(N)** 로 그립니다.
>
> 따라 하기: [시퀀서와 스플라인 안내서](../guide/07-sequencer-spline.md)

<img src="../images/spline.jpg" width="100%" alt="Scene 뷰의 스플라인과 그 위에 깔린 길">


큐 6-5c. 레벨 디자인에서 곡선을 그리고 그 곡선을 따라 길을 깔고, 기둥을 세우고, 물체를 움직입니다. 언리얼 **Spline Component / Spline Mesh**와 유니티 **Splines** 패키지를 따랐습니다. 코드: `Engine/Spline/`(컴포넌트·수학·Scene 뷰 도구), 충돌은 `Engine/Physics/PhysicsWorld.cpp`의 `MakeSplineBody`.

## 언리얼·유니티 이름 대응표

| 언리얼 / 유니티 | 비둘기 | 비고 |
|---|---|---|
| `USplineComponent` / `SplineContainer` | `Spline` 컴포넌트 | 점 목록(오브젝트 공간) + `closed`(닫힌 곡선) |
| Spline Point (Arrive/Leave Tangent, Roll, Scale) | `SplinePoint` (`tangentIn`·`tangentOut`·`roll`·`scale`) | 탄젠트는 점에서의 상대 위치 |
| Point Type Curve(Auto) / Curve(Custom) / Linear | `mode`: `Auto` · `Bezier` · `Linear` | Auto = Catmull-Rom (이웃 점을 지나는 부드러운 곡선) |
| `USplineMeshComponent`, Spline Mesh Actor | `SplineMesh` 컴포넌트 | `Road`(납작한 판) · `Pipe`(관) · `Mesh`(메시를 곡선에 맞춰 휨: `Stretch`/`Repeat`) |
| PCG Spline Sampler, Spline Instantiate | `SplineScatter` 컴포넌트 | 간격·옆 거리·무작위 위치/회전·크기·시드 |
| Spline Animate (유니티), Follow Spline | `SplineFollower` 컴포넌트 | 속도·`Once`/`Loop`/`PingPong`·방향 맞추기·높이 |
| `GetLocationAtTime`, `FindLocationClosestToWorldLocation`, `GetSplineLength` | `Spline.Evaluate(t)` · `ClosestPoint(p)` · `Length()` | C#·Lua·그래프 모두 같은 이름, **월드 좌표** |
| Sequencer의 카메라 레일 / Path | 시퀀서 `path` 트랙 | 섹션 동안 스플라인 처음 → 끝 |

## Scene 뷰의 Spline 도구 (N)

도구 메뉴(Tools ▾)나 **N** 키로 고릅니다. 언리얼의 스플라인 편집처럼:

- **클릭**: 고른 스플라인의 끝에 점 추가(첫 점을 골라 두면 앞에 추가). 스플라인을 고르지 않았으면 첫 클릭이 "Spline" 오브젝트를 새로 만듭니다(그 자리가 원점).
- **Alt + 드래그(곡선 위)**: 그 자리에 점을 끼워 넣고 바로 끕니다. 곡선 밖의 Alt + 드래그는 카메라 회전 그대로.
- **점 드래그**: 이동. **고른 점의 핸들 드래그**: 곡선 모양(그 점은 Bezier가 되고 반대쪽 핸들은 같은 방향, 제 길이).
- **땅에 붙이기**: `Spline.snapToGround`가 켜져 있으면 새 점과 끄는 점이 마우스 아래 표면(지형·바닥·메시, 스플라인 자신은 빼고)에 놓입니다(`groundOffset`만큼 위). 꺼져 있으면 점의 높이 그대로 수평으로.
- **점 줄** (Scene 뷰 도구줄 바로 아래 한 줄, 자리가 모자라면 **»**): `점 3 / 5` · `Auto` `Bezier` `Linear` · `배치`(SplineScatter) · `Loop` · `Roll −/+`(15°) · `Scale −/+`(0.25) · `점 삭제`. 엔진 용어는 영어, 툴팁은 한국어. 오른쪽 통계 칩과 겹치지 않습니다.
- 모든 변경은 `set Spline.points` 명령이고, 드래그 하나(끼워 넣기 포함)가 실행 취소 한 번입니다.
- 다른 도구에서는 고른 스플라인의 곡선만 얇게 보입니다.

Inspector에는 `closed`·`snapToGround`·`groundOffset`이 보이고, 점 목록은 Scene 뷰에서 편집합니다(장면 파일에는 `points` 배열로 저장).

## SplineMesh

- **Road**: 폭 `width`, 두께 `thickness`의 판. 곡선이 **윗면**입니다(그 위를 걸음). 텍스처 v는 거리(폭마다 한 번 반복).
- **Pipe**: 지름 `width`의 관(16각).
- **Mesh**: `mesh`(내장 `bdg:Cube` 등 또는 모델)를 **+Z가 곡선 방향**으로 휩니다. `Repeat`는 `segmentLength`마다 하나씩 이어 붙이고(울타리·레일), `Stretch`는 하나를 전체 길이로 늘립니다. 폭·높이는 메시 크기를 `width`·`thickness`에 맞춘 뒤 점마다의 `scale`을 곱합니다.
- 점의 `roll`은 단면을 비틀고(경사로·뱅크), `scale`은 폭(x)과 높이(y)를 점 사이에서 부드럽게 바꿉니다.
- `collider`(기본 켬): 플레이 때 Jolt **정적 삼각형 메시** 충돌체. 캐릭터·물체가 길 위에 섭니다.
- 스플라인이나 설정이 바뀔 때만 메시를 다시 만듭니다(Scene 뷰·게임 빌드 모두).

## SplineScatter

`배치` 버튼(점 줄 또는 Inspector의 Scatter)으로 스플라인의 자식 "Scatter" 밑에 복사본을 놓습니다(예전 "Scatter"는 지움, 실행 취소 한 번). `prefab`이 있으면 프리팹, 없으면 `mesh`(기본 원기둥 = 기둥). `spacing` 간격, `sideOffset` 옆으로(음수 = 왼쪽), `randomOffset`·`randomYaw` 무작위, `align` 곡선 방향 보기, `scale`, `seed`(같은 시드 = 같은 배치). 최대 500개.

## SplineFollower

플레이 중 오브젝트를 스플라인을 따라 움직입니다. `spline`(비우면 부모), `speed`(m/s), `mode` Once·Loop·PingPong, `align`(엔진 앞쪽 −Z가 진행 방향), `startAt`(0..1), `heightOffset`, `playing` + `Play()`/`Stop()`. 진행 거리는 `distance`(저장 안 함).

## 시퀀서: 카메라 경로 (`path` 트랙)

**+ 트랙 → 스플라인 경로 (카메라 이동)**: 고른 오브젝트(보통 카메라)를 섹션 동안 스플라인의 처음에서 끝까지 옮기고 진행 방향을 보게 합니다. 섹션이 끝나면 끝에 머물고, 다음 섹션이 시작되면 그 스플라인으로. 레인 오른쪽 클릭 → **경로 구간 추가…**에서 스플라인을 고르고, Details의 Spline에서 바꿉니다. 카메라 컷 트랙과 함께 쓰면 컷의 카메라가 레일을 탑니다. 미리보기가 끝나면 원래 위치로 돌아갑니다(restore state).

```jsonl
{"sequence":1,"length":6,"fps":30}
{"track":"path","object":"g12","sections":[{"start":0,"end":6,"target":"g7"}]}
```

## 스크립트·그래프

같은 이름, 월드 좌표(스플라인 오브젝트의 위치·회전·크기 적용). `t`는 **길이 비율**(0 = 처음, 1 = 끝, 같은 간격 = 같은 거리).

```csharp
var road = GameObject.Find("Road")!.GetComponent<Spline>()!;
Vector3 p = road.Evaluate(0.5f);            // 가운데
Vector3 q = road.ClosestPoint(transform.Position);   // 이 오브젝트에서 가장 가까운 곡선 위 점
float len = road.Length();                  // m
float t = road.ClosestT(transform.Position);
Vector3 dir = road.Direction(t);
```

```lua
local s = self.object:Get('Spline')
local p = s:Evaluate(0.5)       -- Vector3
local q = s:ClosestPoint(self.transform.position)
print(s:Length())
```

그래프: `Spline.Evaluate`, `Spline.ClosestPoint`, `Spline.ClosestT`, `Spline.Direction`, `Spline.Length`, `Spline.PointCount` (실행 핀 없는 값 노드).

명령으로도: `call g7 Spline.Evaluate 0.5` → 월드 좌표.

## 구현 현황 (2026-12-11, 레인 C)

- 곡선: 점 사이 3차 베지어, 구간마다 길이표 48칸 → 거리로 위치, 가장 가까운 점은 표에서 고른 뒤 황금분할 탐색. 이동 프레임은 오브젝트의 위쪽을 기준으로 side = up × forward(메시의 좌우가 뒤집히지 않음), roll 적용.
- 스크립트 함수가 월드 좌표를 주도록 `call` 명령·스크립트·그래프가 호출하는 동안 그 오브젝트의 월드 행렬을 알려 줌(`CallWorldScope`).
- 단위 테스트 8개(평가·길이·가장 가까운 점·변형·배치·따라가기·그래프/명령·시퀀서 경로) + Lua 1개.
- `BDG_SPLINE_TEST`(배율 1·2.5) → CI: N + 클릭 네 번으로 그리기, Alt+드래그 끼워 넣기(실행 취소·다시 실행), 점 드래그, 길(경계), 배치 버튼, 점 줄이 뷰 안, 플레이에서 따라가는 수레와 길 위에 떨어지는 상자(땅보다 2 m 위).
  확인: `spline test: draw=1 shortcut=1 insert=1 undo=1 drag=1 road=1 scatter=1 panel=1 collider=1 follow=1 crate=1`
- 그림: `BidulgiAssets/Showcase/shots/spline/1.png` (`BDG_SPLINE_SHOT=1` + `BDG_SCREENSHOT`).
