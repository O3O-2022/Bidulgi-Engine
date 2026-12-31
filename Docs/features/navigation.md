# 길찾기 (AI-1): 내비메시와 NavAgent

> **한눈에 보기**: 정적 콜라이더와 지형에서 걸을 수 있는 바닥(내비메시)을 직접 굽고, `NavAgent`가 그 위를 걸어갑니다. 서로 비켜 가고, 문 같은 움직이는 장애물은 다시 굽지 않고 길을 막았다가 엽니다. 외부 라이브러리(Recast 등)는 쓰지 않습니다.

## 쓰는 법

1. 바닥과 벽에 `Collider`를 붙입니다(정적 물체는 Rigidbody 없이). 지형은 그대로 됩니다.
2. 걸을 물체에 `NavAgent`를 붙입니다. 메시는 Play를 누르면 저절로 구워집니다.
3. 씬 뷰에서 메시를 보거나 설정을 바꾸려면 아무 물체에 `NavSurface`를 붙입니다. 파란 선이 걸을 수 있는 곳, 빨간 선이 장애물이 막은 곳, 노란 선이 실행 중인 경로입니다.
4. 문·상자처럼 움직이는 물체에는 `NavObstacle`을 붙입니다.

## 컴포넌트

| 컴포넌트 | 주요 값 (기본) | 설명 |
|---|---|---|
| `NavSurface` | cellSize 0.25 m, agentRadius 0.4, agentHeight 1.8, maxSlope 45°, stepHeight 0.4, showMesh, showPaths | 씬에 하나. 없으면 기본값 |
| `NavAgent` | speed 3.5 m/s, acceleration 12, stoppingDistance 0.2, radius 0.4, avoidance, faceMovement, turnSpeed 540°/s | status(Idle / Moving / Arrived / Failed), remaining, velocity는 읽기 전용 |
| `NavObstacle` | shape Box / Cylinder, center, size(또는 radius·height) | 덮은 칸을 막고, 치우면 다시 엽니다. 자기 콜라이더는 굽기에서 빠집니다 |

`NavAgent`가 붙은 물체에 Dynamic 또는 Character `Rigidbody`가 있으면 속도를 주어 걷게 하고(중력·충돌은 물리가 처리), 없으면 Transform을 직접 옮깁니다. 물체 원점이 바닥에서 떨어져 있는 높이는 처음 위치에서 재서 유지합니다.

## 코드에서

| 하고 싶은 일 | C# | Lua | 그래프 노드 |
|---|---|---|---|
| 그 자리로 가기 | `Nav.MoveTo(go, pos)` / `Get<NavAgent>().MoveTo(pos)` | `Nav.MoveTo(go, pos)` / `self.gameObject:Get("NavAgent"):MoveTo(pos)` | Nav.MoveTo |
| 물체 따라가기 | `Nav.Follow(go, player)` | `Nav.Follow(go, "Player")` | Nav.Follow |
| 멈추기 | `Nav.Stop(go)` | `Nav.Stop(go)` | Nav.Stop |
| 상태·남은 거리 | `Nav.Status(go)`, `Nav.Remaining(go)` | 같음 | Nav.Status, Nav.Remaining |
| 길만 묻기 | `Nav.TryPath(a, b, out points)` | `local points, length = Nav.Path(a, b)` | — |
| 도착 / 실패 알림 | `OnNavArrived()` / `OnNavFailed()` | `OnNavArrived = function(self) end` | 목적지에 도착할 때 / 길이 없을 때 |

```lua
return Behaviour {
  Start = function(self) self.gameObject:Get("NavAgent"):MoveTo(Vector3(6, 0, 0)) end,
  OnNavArrived = function(self) print("도착") end,
  OnNavFailed = function(self) print("갈 수 없음") end,
}
```

## 동작 규칙

- **굽기**: 0.25 m 격자에 층을 여러 개 둡니다(다리 위와 아래가 따로). 경사가 `maxSlope` 이하이고 머리 위에 `agentHeight`만큼 빈 곳이 있으며 벽·낭떠러지에서 `agentRadius`만큼 떨어진 칸만 남깁니다. 이웃 칸은 높이 차가 `stepHeight` 이하일 때 이어집니다.
- **경로**: A*로 찾은 뒤 곧게 볼 수 있는 모서리만 남겨 부드럽게 만듭니다. 갈 수 없는 곳(다른 섬, 메시 밖)은 바로 `Failed`입니다.
- **목적지**: 목적지가 콜라이더 안(서 있는 캐릭터 등)이면 1.5 m(또는 agentRadius의 4배) 안에서 갈 수 있는 가장 가까운 칸으로 갑니다.
- **비켜 가기**: 몇 가지 속도를 시험해 2초 안에 부딪히지 않는 쪽을 고릅니다. 둘 다 움직이면 절반씩 피합니다.
- **장애물**: 길 위가 막히면 경로를 다시 찾고, 길이 없으면 `Failed`입니다. 더 짧은 길이 새로 열려도 지금 길이 막히지 않으면 바꾸지 않습니다.
- **같은 결과**: 같은 장면과 같은 프레임 간격이면 결과가 같습니다(경로를 워커에서 찾아도 순서와 무관).

## 한계

- 메시는 Play를 누를 때 굽습니다. 실행 중에 정적 지형이 바뀌면 반영되지 않습니다(움직이는 것은 `NavObstacle`).
- 볼록하지 않은 닫힌 모델(삼각형 메시 콜라이더)의 속은 채우지 않아, 큰 모델 안쪽에 갈 수 없는 작은 바닥이 생길 수 있습니다.
- 2D 게임용 길찾기와 점프·사다리 연결은 없습니다.
- 격자는 최대 400만 칸(0.25 m에서 500 m × 500 m)입니다.

## 검사

- 단위 테스트 `Tests/NavTests.cpp`: 빈 바닥, 벽 돌기, 미로, 막힌 목적지, 경사 30°/60°, 계단 0.25/0.8 m, 다리, 낮은 천장, 문(장애물), 지형, 걷기, 마주 오는 두 명, 길이 닫힘.
- 에디터 검사 `BDG_NAV_TEST=1`(tools/ci 그룹 game): 씬 뷰 표시, 문이 닫히면 돌아감, 길이 없으면 실패, 다시 열리면 직진, 물리 캐릭터, 따라가기, C#·Lua·그래프.
