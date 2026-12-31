# 행동 트리 (AI-2): `.btree`와 BehaviorTree

> **한눈에 보기**: 적이 무엇을 할지 나무 모양으로 적습니다. 위에서부터 고르고(선택), 차례로 하고(순서대로), 조건이 바뀌면 하던 일을 끊습니다. 작업은 Lua·C#으로도 만듭니다. Graph 화면에서 편집하고, Play 중에는 실행 중인 가지가 테두리로 표시됩니다.

<img src="../images/behavior-tree.jpg" width="100%" alt="플레이 중인 행동 트리: 실행 중인 가지에 테두리">

## 쓰는 법

1. Graph 화면의 파일 고르기에서 **새 행동 트리 만들기**(또는 `.btree` 파일을 직접 작성).
2. 적 물체에 `BehaviorTree` 컴포넌트를 붙이고 `tree`에 파일 이름을 넣습니다. 이동 작업에는 `NavAgent`가 필요합니다([길찾기](navigation.md)).
3. Play.

편집 화면: 왼쪽 노드의 실행 점에서 오른쪽 노드로 선을 이으면 부모-자식입니다. **자식은 위에 있는 것부터** 실행합니다. `if`와 `services`는 JSON 글자 그대로 고칩니다. 블랙보드 키(파일 첫 줄)는 글자 편집기에서 고칩니다.

## 파일 형식 (JSONL)

```json
{"v":1,"keys":{"target":{"type":"object"}}}
{"id":"root","type":"Selector"}
{"id":"fight","type":"Sequence","parent":"root","if":[{"type":"Blackboard","key":"target","op":"set","abort":"both"}]}
{"id":"go","type":"MoveTo","parent":"fight","key":"target","acceptance":1.5}
{"id":"face","type":"FaceTarget","parent":"fight","key":"target"}
{"id":"hit","type":"Script","parent":"fight","name":"Attack"}
{"id":"patrol","type":"Sequence","parent":"root"}
{"id":"a","type":"MoveTo","parent":"patrol","position":[-5,0,-3]}
{"id":"w","type":"Wait","parent":"patrol","seconds":1,"random":0.5}
```

첫 줄의 `keys`는 블랙보드의 키와 처음 값(`"type"`: object, number, bool, vec3, string)입니다. 그다음 한 줄이 노드 하나이고, 같은 부모의 자식은 **파일에 적힌 순서**로 실행합니다.

## 노드

| 종류 | 값 | 하는 일 |
|---|---|---|
| `Selector` | — | 자식을 위에서부터 해 보고 하나가 성공하면 성공 |
| `Sequence` | — | 모두 성공해야 성공, 하나가 실패하면 실패 |
| `MoveTo` | key(물체 또는 위치) 또는 position, acceptance | NavAgent로 걸어감. 물체면 따라감 |
| `FaceTarget` | key, speed(도/초) | 그쪽으로 돌아봄 |
| `PlayAnimation` | clip + seconds, 또는 montage | Animator 재생. montage면 끝날 때까지 |
| `Wait` | seconds, random | 기다림 |
| `Set` | key, value | 블랙보드에 넣기 |
| `Script` | name | 물체의 스크립트에 `name` 이벤트를 보내고 `BT.Finish`를 기다림 |

그 밖의 이름을 `type`에 쓰면 그 이름의 스크립트 작업이 됩니다.

## 데코레이터 (`"if"`)

| type | 값 | 뜻 |
|---|---|---|
| `Blackboard` | key, op(set, unset, ==, !=, <, <=, >, >=), value, abort | 조건. 거짓이면 실패 |
| `Invert` / `Succeed` | — | 결과 뒤집기 / 늘 성공 |
| `Loop` | count | 성공하는 동안 count번 |
| `Cooldown` | seconds | 끝난 뒤 그 시간 동안 다시 하지 않음 |
| `TimeLimit` | seconds | 넘기면 끊고 실패 |

`abort`: `self`(조건이 거짓이 되면 자기를 끊음), `lower`(조건이 **참으로 바뀌면** 아래쪽 형제를 끊고 자기부터), `both`, 기본 `none`.

## 서비스 (`"services"`)

가지가 실행되는 동안 `interval`(기본 0.5초)마다 돕니다. `{"type":"Distance","key":"target","out":"distance"}`는 거리를 블랙보드에 씁니다. `{"type":"Script","name":"Look"}`는 스크립트에 이벤트를 보냅니다.

## 코드에서

| 하고 싶은 일 | C# | Lua | 그래프 노드 |
|---|---|---|---|
| 작업 끝내기 | `BT.Finish(gameObject, true)` | `BT.Finish(self.gameObject, true)` | BT.Finish |
| 블랙보드 쓰기 | `BT.Set(gameObject, "target", player)` | `BT.Set(self.gameObject, "target", player)` | BT.Set |
| 블랙보드 읽기 | `BT.GetFloat(gameObject, "distance")` | `BT.Get(self.gameObject, "distance")` | BT.Get |

```lua
return Behaviour {
  Attack = function(self) wait(0.5); BT.Finish(self.gameObject, true) end,  -- "Script" name Attack
  AttackAbort = function(self) end,                                        -- 트리가 그만두게 할 때
}
```

```csharp
async void Attack() { await Wait(0.5f); BT.Finish(gameObject); }
```

작업은 `BT.Finish`를 부를 때까지 실행 중입니다. 그 이름의 이벤트를 받는 스크립트가 없으면 끝나지 않으므로 `TimeLimit`을 걸어 두면 안전합니다.

## 한계

- `.btree`를 고친 것은 다음 Play부터 적용됩니다.
- 병렬(Parallel) 노드와 하위 트리 불러오기는 없습니다.
- 데코레이터와 서비스는 편집 화면에서 JSON 글자로 고칩니다.

## 검사

- 단위 테스트 `Tests/BehaviorTreeTests.cpp`: 읽기, 순서, abort, 실패, Wait·Loop·Invert·Cooldown, TimeLimit·서비스, 편집 화면 왕복.
- 에디터 검사 `BDG_BTREE_TEST=1`(tools/ci 그룹 game): 편집 화면(오류 없음, 노드 추가와 실행 취소), 순찰 → 대상이 생기면 끊고 추격 → 공격(Lua) → 잃으면 순찰, 실행 중 표시, C# 작업.
