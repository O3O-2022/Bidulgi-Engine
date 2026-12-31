# 감지 (AI-3): AIPerception

> **한눈에 보기**: 적이 무엇을 알아차리는지 정합니다. 눈(거리·시야각·벽), 귀(소리 사건), 기억(안 보인 지 얼마면 잊는지). 결과는 행동 트리의 블랙보드와 스크립트 이벤트로 옵니다.

## 쓰는 법

1. 적에게 `AIPerception`을 붙이고 `targets`에 찾을 물체 이름의 앞부분을 적습니다(기본 `Player`, 쉼표로 여러 개).
2. 행동 트리를 쓰면 블랙보드에 저절로 채워집니다. 아니면 스크립트에서 `OnTargetSeen` 등을 받습니다.
3. 소리는 `AI.MakeNoise(위치, 크기, 낸 물체)`를 불러야 들립니다(총소리·발소리를 게임이 정합니다).

## 값

| 값 | 기본 | 뜻 |
|---|---|---|
| `sightRange` | 15 m | 0이면 못 봄 |
| `sightAngle` | 100° | 앞(−Z)을 중심으로 한 전체 각 |
| `nearRange` | 2 m | 이 안은 방향과 상관없이 알아차림(벽은 여전히 가림) |
| `eyeHeight`, `targetHeight` | 0.7, 0.3 m | **물체 원점에서** 눈 높이와 바라보는 높이. 원점이 발에 있으면 1.6, 1.0 정도로 |
| `hearingRange` | 12 m | 크기 1인 소리를 듣는 거리(크기 2면 두 배). 벽은 소리를 막지 않음 |
| `forgetTime` | 4 s | 보이지도 들리지도 않으면 이 시간 뒤 잊음 |
| `interval` | 0.1 s | 둘러보는 간격(여럿이면 서로 어긋나게) |

벽 가림은 물리 광선으로 잽니다. 자기와 대상(그 자식 포함)은 빼고, 트리거는 통과합니다. 콜라이더가 없는 벽은 가리지 않습니다.

## 블랙보드 (행동 트리)

| 키 | 값 |
|---|---|
| `target` | 지금 대상의 id(보이는 것 우선, 그다음 가까운 것). 잊으면 빈 값 |
| `seen` | 지금 보이는지 |
| `lastKnown` | 마지막으로 보거나 들은 위치. `forgetTime`이 지나면 빈 값 |

추천 모양: `seen`이면 `target`으로 MoveTo(`abort both`), 아니면 `lastKnown`으로 MoveTo, 아니면 순찰. `target`만 조건으로 쓰면 벽 뒤에서도 대상의 실제 위치를 따라갑니다.

## 코드에서

| 하고 싶은 일 | C# | Lua | 그래프 노드 |
|---|---|---|---|
| 소리 내기 | `AI.MakeNoise(pos, 1, gameObject)` | `AI.MakeNoise(pos, 1, self.gameObject)` | AI.MakeNoise |
| 보이는지 | `AI.CanSee(gameObject, player)` | `AI.CanSee(self.gameObject, player)` | AI.CanSee |
| 대상 | `AI.Target(gameObject)` | `AI.Target(self.gameObject)` | AI.Target |
| 알림 | `OnTargetSeen()`, `OnTargetLost()`, `OnNoiseHeard()` | 같은 이름의 함수(`info.other`) | 대상이 보일 때 / 잊을 때 / 소리를 들을 때 |

## 검사

- 단위 테스트 `Tests/PerceptionTests.cpp`: 거리·각도·가림·근접, 기억과 잊기, 대상 고르기, 청각.
- 에디터 검사 `BDG_SENSE_TEST=1`(tools/ci 그룹 game): 벽 뒤·등 뒤는 못 봄, 보면 쫓아감, 멀어지면 잊음, 소리 난 곳으로 감, C#·Lua 알림.
