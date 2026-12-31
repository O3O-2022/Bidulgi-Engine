# 애니메이션

> **한눈에 보기** — Animation 작업 공간에서 클립 위에 덮어쓰는 **관절 키 레이어**, **몽타주·Notify·Notify State**, 상태 머신과 포즈 그래프로 된 **Anim Graph**를 언리얼식으로 편집합니다.
>
> 따라 하기: [애니메이션 안내서](../guide/04-animation.md)

| | |
|---|---|
| <img src="../images/animation-montage.jpg" alt="몽타주 섹션과 Notify State 트랙"> | <img src="../images/animgraph.jpg" alt="Anim Graph 상태 머신"> |


애니메이션은 두 축으로 나눕니다.

| 축 | 하는 일 | 방식 |
|---|---|---|
| **애니메이션 그래프** | 캐릭터가 실행 중에 어떤 동작을 어떻게 섞어 재생할지 (로직) | **Graph의 상위호환** (언리얼 Animation Blueprint에 해당) + 속도 업그레이드 |
| **타임라인 도구** | 클립 자체를 만들고 다듬기, UI 애니메이션, 컷신 | 블렌더 애니메이션 도구 + 언리얼 Sequencer |

---

## 1. 애니메이션 그래프

### 언리얼과 같은 구조

| 요소 | 내용 |
|---|---|
| **Event Graph** | 매 프레임 캐릭터 상태를 읽어 변수(속도, 공중 여부 등)를 갱신 |
| **Anim Graph** | 최종 포즈를 만드는 그래프. 결과는 Output Pose 노드로 |
| **State Machine** | 상태(Idle, Move, Jump…)와 전환 규칙, Conduit(분기용 빈 상태) |
| **Blend Space 1D / 2D** | 속도·방향 같은 값으로 여러 클립을 연속으로 섞기 |
| **Anim Montage** | 공격·상호작용처럼 코드에서 직접 재생하는 클립. 슬롯, 섹션, 분기 |
| **Slot / Layered Blend** | 상체만 다른 동작 (뼈 기준 레이어 섞기) |
| **Anim Notify / Notify State** | 클립의 특정 시점에 이벤트 (발소리, 타격 판정 시작·끝) |
| **Sync Group** | 걷기·뛰기 클립의 발 위치를 맞춰서 섞기 |
| **Linked Anim Layers** | 무기별로 애니메이션 묶음을 갈아 끼우기 |
| **IK 노드** | Two-Bone IK, FABRIK, 발 IK(지면 맞추기), Look-At |
| **Anim Curve** | 클립에 담긴 값 곡선 (표정, 머티리얼 파라미터 구동) |
| **Root Motion** | 클립의 이동량으로 캐릭터를 움직이기 |
| **리타게팅** | 뼈 구조가 다른 캐릭터에 같은 애니메이션 적용 |

### Graph의 상위호환 (2026-11-21 확정)

정식 이름은 **애니메이션 그래프**(`.animgraph`, 컴포넌트 `AnimGraph`)입니다. "애니메이션 블루프린트"라는 이름은 쓰지 않습니다.

애니메이션 그래프는 별도 시스템이 아니라 **Graph에 애니메이션 전용 기능을 더한 것**입니다. Graph에서 되는 것은 전부 그대로 됩니다.

| | Graph (`.graph`) | 애니메이션 그래프 (`.animgraph`) |
|---|---|---|
| 노드 문법, 변수, 함수, 매크로, 이벤트 | ✓ | ✓ 같음 |
| 에디터 화면, 단축키, 디버거, 텍스트 저장 형식 | ✓ | ✓ 같음 |
| 코드 호출 (C#, C++, Lua, Python) | ✓ | ✓ 같음 |
| 컴파일러 (VM, 이후 AOT) | ✓ | ✓ 같음 + 포즈 전용 최적화 |
| **이벤트 그래프** (매 프레임 변수 계산) | — | ✓ 일반 Graph와 똑같음 |
| **포즈 그래프** (포즈 노드: 클립 재생, 블렌드, 블렌드 스페이스, IK, 레이어) | — | ✓ 추가 |
| **상태 머신** (상태, 전이 규칙, 전이 블렌드) | — | ✓ 추가 |
| 노티파이, 몽타주 슬롯, 싱크 그룹, 커브 | — | ✓ 추가 |
| 워커 스레드 평가 (`[ThreadSafe]` 검사) | — | ✓ 추가 |

- 파일 형식도 Graph 형식에 섹션만 더한 구조라, Graph를 다루는 도구(AI 포함)가 애니메이션 그래프도 그대로 읽습니다.
- 일반 Graph를 애니메이션 그래프로 바꾸면 기존 노드는 이벤트 그래프로 들어갑니다. 반대는 포즈·상태 머신 섹션이 없을 때만 됩니다.
- 추가 기능은 Graph의 확장 표시(`[Extendable]`)로 붙이므로, 나중에 다른 전용 그래프(예: AI 행동 그래프)도 같은 방식으로 만듭니다.

### 업그레이드: 속도

| 언리얼의 불편 | 이 엔진 |
|---|---|
| 스레드 안전 업데이트를 사람이 직접 켜고 지켜야 함 | **기본이 스레드 안전.** Event Graph를 "변수 읽기(게임 스레드)"와 "포즈 계산(워커 스레드)"으로 엔진이 강제로 나눔. 변수 읽기는 속성 경로로 자동 처리 |
| 캐릭터가 많으면 직접 예산 관리 | **업데이트 예산 관리 내장**: 거리·화면 크기에 따라 업데이트 빈도를 자동으로 낮추고, 화면 밖에서는 생략 |
| 그래프 해석 비용 | 그래프와 같은 컴파일러 사용 → 에디터는 VM, 빌드는 네이티브 ([visual-scripting](visual-scripting.md)) |
| 인스턴스마다 따로 평가 | 같은 애니메이션 그래프를 쓰는 캐릭터들을 **묶어서 평가** |
| 포즈 섞기 | SIMD 블렌딩 |

### 업그레이드: 텍스트 저장

언리얼은 바이너리라 AI가 읽고 고칠 수 없습니다. 이 엔진은 텍스트입니다.

```jsonc
// anim/ABP_Knight.animgraph
{"v":1, "skeleton":"models/knight.glb",
 "vars":{"speed":"float", "inAir":"bool", "aim":"float"},
 "update":{
   "speed": "owner.CharacterController.velocity.xz.length",
   "inAir": "owner.CharacterController.airborne"},
 "stateMachines":{"Locomotion":{
   "entry":"Idle",
   "states":{
     "Idle": {"play":"anim/knight_idle.anim"},
     "Move": {"blendSpace":"anim/BS_KnightMove.blend1d", "x":"speed"},
     "Jump": {"play":"anim/knight_jump.anim", "loop":false}},
   "transitions":[
     {"from":"Idle", "to":"Move", "when":"speed > 0.1",  "blend":0.2},
     {"from":"Move", "to":"Idle", "when":"speed < 0.1",  "blend":0.25},
     {"from":"*",    "to":"Jump", "when":"inAir",        "blend":0.1},
     {"from":"Jump", "to":"Idle", "when":{"fn":"LandedCleanly"}, "blend":0.15}]}},
 "pipeline":["Locomotion", {"slot":"UpperBody", "fromBone":"spine_01"}, {"ik":"FootIK"}, "Output"]}
```

- `update`는 **속성 경로만** 씁니다 (게임 스레드에서 안전하게 읽기 위해).
- 전환 조건 `when`은 단순 비교만 허용합니다: `변수 비교연산 상수`, `&&`, `||`, `!`. 복잡한 조건은 `{"fn":"함수이름"}`으로 그래프 함수를 부릅니다. 식 언어가 커지는 것을 막기 위한 제한입니다.
- `pipeline`은 Anim Graph를 일직선으로 쓴 것. 복잡한 그래프는 그래프와 같은 노드 형식(`"graph":[...]`)도 지원합니다.

### 압축 보기 (`bdg anim view`)

```
ABP_Knight  skeleton=knight.glb
vars      speed:float  inAir:bool  aim:float
Locomotion  Idle ⇄ Move (speed>0.1 / speed<0.1)   * → Jump (inAir)   Jump → Idle (LandedCleanly)
pipeline  Locomotion → Slot UpperBody(spine_01) → FootIK → Output
```

### 2D에서도 같은 구조

스프라이트 애니메이션도 같은 상태 머신을 씁니다 (상태의 `play`가 스프라이트 시트 클립). 2D와 3D 캐릭터 로직을 같은 방식으로 만듭니다.

### 에디터 화면

```
┌ 미리보기 (캐릭터) ───────────┬ Anim Graph / State Machine ──────────────────┐
│                             │   [Idle] ──speed>0.1──▶ [Move]                │
│        (캐릭터 3D 뷰)         │      ▲ ◀──speed<0.1───                        │
│                             │      └──── [Jump] ◀── * (inAir)               │
├ 변수 (실행 중 값 표시) ───────┤                                              │
│ speed 3.2   inAir false     │  Locomotion → Slot UpperBody → FootIK → Out  │
├ 에셋 ────────────────────────┴──────────────────────────────────────────────┤
│ knight_idle  knight_run  BS_KnightMove  knight_jump  AM_Attack (Montage)    │
└─────────────────────────────────────────────────────────────────────────────┘
```

- Play 중에 현재 상태와 전환이 강조되고, 변수 값이 실시간으로 보입니다 (언리얼과 동일).
- 미리보기에서 변수를 슬라이더로 바꿔 보며 전환을 시험할 수 있습니다.

### 스크립트에서 사용

> 데이터를 넘기는 방법(당겨 오기·밀어 넣기), Notify·상태 이벤트가 코드로 전달되는 방식, 프레임 순서와 스레드 규칙은 [interop](../architecture/interop.md)에 정리했습니다.

```csharp
var anim = GetComponent<AnimGraph>();
anim.PlayMontage("anim/AM_Attack.montage", section: "Combo2");
anim.SetLayer("Weapon", "anim/ALI_Sword.animlayer");
```

---

## 2. 타임라인 도구 (블렌더식)

블렌더 전체(모델링, 스컬프팅)를 넣지 않고 **블렌더의 애니메이션 도구만** 내장합니다. 모델링은 블렌더와 연동합니다.

| 도구 | 역할 | 출처 |
|---|---|---|
| Timeline / Sequencer | 트랙 기반 편집. UI, 카메라, 오브젝트, 오디오, 이벤트를 한 타임라인에서 (컷신 포함) | 언리얼 Sequencer |
| Dope Sheet | 키프레임을 한눈에 보고 끌어서 옮기기, 복사/붙여넣기 | 블렌더 |
| Graph Editor | 베지어 커브로 이징 편집, 핸들 조작 | 블렌더 |
| 자동 키 (녹화) | 녹화 중에 Inspector/Details 값을 바꾸면 키프레임 자동 생성 | 블렌더 |
| Notify 트랙 | 클립에 Anim Notify를 찍는 트랙 (애니메이션 그래프와 연결) | 언리얼 |

- 리플렉션 덕분에 **Inspector에 보이는 값이면 무엇이든** 키프레임을 넣을 수 있습니다.
- UI Designer 아래에도 같은 타임라인이 붙습니다.

### 애니메이션 클립 (`.anim`)

```jsonc
// anim/menu_open.anim
{"v":1, "length":0.4, "loop":false, "tracks":[
  {"target":"Panel",   "prop":"opacity", "keys":[[0,0], [0.25,1,"easeOut"]]},
  {"target":"Panel",   "prop":"pos.y",   "keys":[[0,-40], [0.4,0,"spring"]]},
  {"target":"PlayBtn", "prop":"scale",   "keys":[[0.15,0.8], [0.4,1,"backOut"]]},
  {"target":"@self",   "event":"Menu.OnOpened", "at":0.4}
]}
```

- 키: `[시간, 값]` 또는 `[시간, 값, 이징]`
- 이징 프리셋: `linear`, `step`, `easeIn`, `easeOut`, `easeInOut`, `backOut`, `spring`
- 직접 커브: `[0.25, 1, {"in":[-0.1,0], "out":[0.1,0.2]}]` (베지어 핸들)
- `target`은 위젯·오브젝트의 **id**(이름이 아님), `prop`은 속성 경로
- 스켈레탈 클립은 glTF에서 가져온 데이터를 참조하고, Notify와 Curve만 텍스트로 덧붙입니다.

### Animation 워크스페이스

```
┌ 미리보기 (대상 위젯 또는 씬) ─────────────────────────────────────────┐
├ 트랙 ────────────┬ [Dope Sheet | Graph] ─────────────────────────────┤
│ ▾ Panel          │ 0.0   0.1   0.2   0.3   0.4                      │
│     opacity      │ ◆─────────────◆                                  │
│     pos.y        │ ◆───────────────────────◆                        │
│ ▾ PlayBtn        │         │                                        │
│     scale        │       ◆─┼───────────────◆                        │
│ [● 녹화] [▶] [⏮]  │         ▲ 재생 헤드                                │
└──────────────────┴──────────────────────────────────────────────────┘
```

### 블렌더 연동

- 블렌더에서 저장하면 glTF로 자동 내보내고 엔진이 핫 리로드 (블렌더 애드온 제공)
- 장기적으로 간단한 메시 편집(ProBuilder 수준)은 검토하되, 본격 모델링은 블렌더에 맡김

### 스크립트에서 재생

```csharp
GetComponent<Animation>().Play("anim/menu_open.anim");
```

```python
bidulgi.anim.key("Panel", "opacity", t=0.25, value=1, ease="easeOut")
```

---

## 개발 순서

| 단계 | 내용 |
|---|---|
| 1 | 클립 재생, 타임라인과 Dope Sheet (UI 애니메이션) |
| 2 | 스켈레탈 클립 임포트, State Machine, Blend Space |
| 3 | Montage, Slot, Notify, Sync Group |
| 4 | 스레드 분리 강제, 업데이트 예산, 묶음 평가 |
| 5 | IK, Linked Layers, 리타게팅, Root Motion |
| 6 | Graph Editor, 컷신용 Sequencer |

### 구현 현황 — 7-1 첫 부분 (2026-11-25)

처음 쓸 수 있는 부분만 먼저 넣었습니다 (`Engine/Anim/`). 위 그래프 형식의 **부분 집합**이고, 같은 파일이 나중 기능을 더해도 그대로 읽힙니다.

- **임포트**: glTF(cgltf)와 FBX(ufbx)에서 스킨·스켈레톤·클립. 스켈레톤 = 스킨이 쓰는 노드와 그 조상(움직이는 아마추어 노드도 따라감), 부모가 먼저. 정점당 영향 4개(큰 것, 합 1). FBX 애니메이션 스택은 30 fps로 샘플("Armature|Run" → 클립 이름 "Run"). glTF CUBICSPLINE은 키 값만 선형으로.
- **렌더**: GPU 스키닝(컴퓨트 셰이더)이 물체마다 포즈 메시를 다시 써서, 그림자·프리패스·모든 품질 단계가 보통 메시처럼 그립니다. 경계는 관절별 상자를 스킨 행렬로 옮긴 것(포즈를 따라감). 플레이가 아닐 때는 휴지 포즈.
- **컴포넌트 이름은 `Animator`** (문서의 `AnimGraph` 대신: 유니티·쉬운 API와 같은 이름, 허브 지시). 필드: `graph`(.animgraph), `clip`(처음 상태/클립), `speed`, `crossFade`(Play 기본 페이드), `rootMotion`.
- **`.animgraph`에서 지금 읽는 것**: `skeleton`, `vars`(float·int·bool·trigger), 첫 `stateMachines` 하나 — `entry`, `states`의 `play`(모델의 클립 이름)·`loop`·`speed`·`events`(`[{"event":"Footstep","at":0.25}]`, 클립 초), `transitions`의 `from`(`*` = 아무 상태)·`to`·`when`(`변수 비교 상수`, 이름만 = bool/trigger, `!`·`&&`·`||`, 괄호 없음)·`exitTime`(정규화 시간)·`blend`(초). 트리거는 그 전환이 쓰면 꺼짐.
- **루트 모션**: 최상위 스킨 관절의 수평 이동을 포즈에서 빼서 Transform으로 옮김(루프가 넘어갈 때도 이어짐).
- **스크립트**: `var a = Get<Animator>(); a.Play("Run"); a.SetFloat("Speed", 3); a.SetTrigger("Jump"); a.CurrentState();` — 이벤트는 `void OnAnimationEvent(string name)`. 같은 프레임에 반영(스크립트 다음에 애니메이션 갱신).
- **에디터**: 플레이 중 Inspector의 Animator 카드에 상태(전환 %)와 변수 값, Project에서 스킨 모델을 고르면 Inspector 미리보기가 첫 클립을 반복 재생.
- **테스트 캐릭터**: 다운로드 없이 코드로 만든 리그(`Anim/TestRig.*`: 3관절 기둥 + Idle·Run·Jump, 상태 머신).

**남은 것**: 블렌드 스페이스, IK·래그돌(7-1b), 그래프 편집기, 여러 상태 머신·레이어·`pipeline`·`update`·그래프 함수(`{"fn":…}`), `.anim` 클립 파일의 노티파이·커브, 다른 파일의 클립(리타게팅), 스킨 없는 노드 애니메이션, 모프 타깃, 듀얼 쿼터니언, 워커 스레드·묶음 평가·업데이트 예산, 포즈 기준 피킹.
(블렌드 스페이스·레이어·IK·래그돌은 아래 둘째 부분에서 넣었습니다.)

### 구현 현황 — 7-1 둘째 부분과 7-1b 첫 부분 (2026-11-25)

**블렌드 스페이스** — 상태가 클립 대신 블렌드 스페이스를 가집니다 (지금은 상태 안에 바로 씀, 파일 `.blend1d`/`.blend2d`는 다음):

```jsonc
"Move":{"blendSpace":{"x":"Speed", "samples":[{"clip":"Idle","x":0}, {"clip":"Walk","x":1.6}, {"clip":"Run","x":5}]},
        "events":[{"event":"Footstep","at":0.25}]},          // 블렌드 상태의 at은 정규화 시간 0..1
"Strafe":{"blendSpace":{"x":"MoveX", "y":"MoveY", "samples":[{"clip":"Idle","x":0,"y":0}, {"clip":"Walk","x":0,"y":1}, ...]}}
```

- 1D는 x에서 이웃한 두 샘플을 선형으로, 2D는 **그래디언트 밴드**(유니티 freeform cartesian)로 섞습니다: 샘플 위치에서는 그 클립만, 사이는 부드럽게, 가중치 합은 1.
- 섞이는 클립은 **정규화 시간으로 발을 맞춥니다**(걷기 1 s와 달리기 0.66 s가 같은 박자). 길이는 가중치로 섞은 길이.
- 루트 모션은 섞인 클립마다 가중치대로 더합니다.

**레이어** — 첫 상태 머신이 기본 레이어(모든 뼈), `layers`가 다른 머신을 본 마스크 위에 얹습니다:

```jsonc
"layers":[{"name":"UpperBody", "machine":"Arms", "fromBone":"RightUpperArm", "weight":"Wave", "mode":"override"},
          {"name":"Lean", "machine":"Lean", "fromBone":"Spine", "weight":0.5, "mode":"additive"}]
```

- 마스크: `fromBone`(그 뼈와 아래 전부) 또는 `bones` 목록. `weight`: 숫자 또는 변수 이름(매 프레임 그 값, C#은 `SetFloat`). 변수가 없으면 C# `SetLayerWeight(이름, w)`.
- override는 마스크 뼈를 레이어 포즈 쪽으로, additive는 레이어 클립의 **첫 프레임 대비 움직임**을 더합니다.
- `Play("상태")`는 그 상태가 있는 첫 레이어에서 재생합니다.

**IK (7-1b)** — `Anim/IK.*` 해법 + 컴포넌트 `AnimatorIK`(플레이 중 매 프레임, 클립·레이어 다음, 스키닝 전):

| 기능 | 방식 | 설정 |
|---|---|---|
| 발 IK (경사·계단) | 발밑으로 물리 레이캐스트(자기·부모 몸체 제외), 클립의 발 높이는 지형 위에 그대로 유지(걷기 스윙 보존), 낮은 쪽 발에 맞춰 골반을 내림, Two-Bone IK(무릎은 앞으로), 부드럽게 | footIK, leftFoot / rightFoot, maxStep, footHeight(0 = 휴지 포즈에서), smoothing |
| Look-At / 에임 오프셋 | 머리가 대상을 보게, 머리 위 두 뼈가 `aimSpine` 몫을 나눠 돎, 최대 각도 제한 | lookAt(물체), head, lookWeight, aimSpine, maxLookAngle |
| 손 뻗기 | Two-Bone IK (팔꿈치는 뒤·아래) | reachTarget, hand, reachWeight |
| 체인 | FABRIK (꼬리·촉수·긴 팔) | chainEnd, chainLength, chainTarget |

- 모델은 **+Z를 앞**(glTF 규칙)으로 봅니다. 뼈 이름이 다르면 컴포넌트에서 바꿉니다.

**래그돌** — 컴포넌트 `Ragdoll`: `Activate()`(C#, 예: 죽을 때) 또는 `active`를 켜면 스킨 뼈마다 캡슐(뼈 길이·`thickness`)과 부모 뼈와의 스윙/트위스트 조인트(`swingLimit`, `twistLimit`)가 생기고, 현재 포즈·몸 속도에서 물리가 이어받습니다. 같은 래그돌의 뼈끼리는 충돌하지 않습니다(조인트가 붙잡음). 끄면 애니메이터로 돌아갑니다.

**물리 쪽 추가 (PHI)** — `Raycast`(가장 가까운 단단한 면, 트리거 제외, 무시 목록), 스윙트위스트 조인트, 충돌 그룹. C#: `Physics.Raycast(origin, direction, out RaycastHit hit, maxDistance, ignore...)`.

**테스트 캐릭터** — 코드로 만든 휴머노이드(`MakeHumanoidGltf`, CC0): 17관절, 상자 몸, 1.92 m, 클립 Idle·Walk·Run·WalkBack·StrafeLeft·StrafeRight·Jump·Wave·LeanAdd. 3인칭 템플릿이 이 캐릭터를 씁니다.

**남은 것**: 블렌드 스페이스 파일, 그래프 편집기, 스프링 본·옷, 래그돌 자기 충돌·편집기·부분 래그돌(히트 반응)·애니메이션으로 돌아갈 때 블렌드, 발 회전을 경사면에 맞추기, CCD, Box2D 레이캐스트, 몽타주·싱크 그룹, 워커 스레드 평가.

---

## IK와 물리 애니메이션 (2026-11-23 보강)

### IK (역운동학)

모두 애니메이션 그래프의 **포즈 노드**이고, 워커 스레드에서 평가합니다. 스크립트에서도 같은 이름으로 목표를 넣습니다(`anim.SetIKTarget("RightHand", grip)`).

| 노드 | 용도 | 단계 |
|---|---|---|
| **Two-Bone IK** | 팔·다리 (어깨-팔꿈치-손), 무기 잡은 손을 총에 붙이기 | M7 |
| **Look-At / Aim** | 머리·상체가 목표를 봄, 조준 오프셋(Aim Offset) 블렌드 스페이스 | M7 |
| **발 IK (Foot Placement)** | 계단·경사면에 발 맞추기, 골반 높이 보정, 발목 기울기 | M7 |
| **FABRIK / CCD** | 꼬리·촉수·척추 같은 긴 체인 | M7 |
| **손 IK (Hand Placement)** | 문고리·사다리·벽 짚기, 상호작용 지점에 손 붙이기 | 1.0 |
| **전신 IK (Full-Body IK)** | 여러 목표(양손·양발·골반)를 동시에 만족, 무게 중심 유지 | 1.0 이후 |
| **IK 리그 편집기** | 체인·제약(관절 각도 제한)·목표를 에디터에서 설정, 뷰포트 기즈모로 목표 끌기 | 1.0 |

### 물리 애니메이션

물리는 물리 추상 계층(PHI, 기본 Jolt)을 씁니다 ([physics](../architecture/physics.md)).

| 기능 | 내용 | 단계 |
|---|---|---|
| **래그돌** | 캐릭터별 물리 바디(캡슐)·관절 제약 자동 생성 → 편집. 죽을 때 애니메이션에서 래그돌로 부드럽게 전환 | M7 |
| **부분 래그돌·블렌드** | 상체만 물리, 맞은 부위만 잠깐 물리(히트 리액션), 물리 ↔ 애니메이션 가중치 블렌드 | 1.0 |
| **물리 애니메이션 (Active Ragdoll)** | 뼈마다 모터가 애니메이션 포즈를 따라가도록 힘을 줌 → 부딪히면 자연스럽게 휘청이고 다시 자세를 잡음 (언리얼 Physical Animation Component에 해당). 강도·감쇠를 부위별로 | 1.0 이후 |
| **일어나기 (Get-Up)** | 래그돌이 멈추면 엎드림/누움을 판별해 일어나기 애니메이션으로 이어 붙임 | 1.0 이후 |
| **2차 움직임 (스프링 본)** | 머리카락·옷자락·장신구·꼬리 흔들림, 가벼운 스프링 계산(물리 엔진 없이도) | M7 |
| **천·머리카락 시뮬레이션** | 천은 GPU 물리(PBD) 또는 CPU, 머리카락은 가닥 시뮬레이션 | L 트랙 |
| **모션 매칭** | 큰 동작 데이터베이스에서 다음 포즈를 검색 (상태 머신 대신), 대형 게임용 | L 트랙 |

### 디버그·도구

- 뷰포트에서 IK 체인·목표·관절 제한, 래그돌 바디·관절을 겹쳐 표시.
- 실행 중 상태 디버거에서 IK 가중치·물리 블렌드 값을 실시간 그래프로.
- 텍스트 형식: 물리 바디·관절 설정은 `.physbody.jsonl`(캐릭터별), IK 리그는 `.ikrig.jsonl` — AI가 "왼쪽 무릎 각도 제한 0~140도"를 한 줄로 수정.
- 결정론: 멀티플레이·리플레이용으로 래그돌은 Jolt 결정론 모드를 선택할 수 있음.
---

## 애니메이션 편집 (레인 C, 2026-12-02)

언리얼 애니메이션 에디터처럼 **에디터 안에서** 클립 위에 키를 얹고, 몽타주를 만들고, 노티파이를 놓습니다. 모든 편집은 텍스트 파일(`.animedit`·`.montage`·`.anim`)이고 명령 버스 명령 하나(`animasset`)라서 Ctrl+Z / Ctrl+Y가 됩니다. 코드: `Engine/Anim/AnimEdit.*`(레이어·노티파이·파일), `Montage.*`(몽타주 런타임), `AnimAssets.*`(문서 저장소·명령), `NotifyRunner.*`(플레이 중 소리·이펙트·C# 호출), `Runtime/AnimEditor.*`(편집기 화면).

### 언리얼 이름 대응표

| 언리얼 | 비둘기 | 비고 |
|---|---|---|
| Animation Editor (Persona) | **Animation 워크스페이스 탭** | Scene 패널 위에 툴바·스켈레톤 트리·타임라인. 고른 오브젝트(Animator + 스킨 모델)를 미리 봄 |
| Skeleton Tree / 뷰포트 본 선택 | 왼쪽 스켈레톤 트리, 뷰포트의 관절 점 클릭 | 키가 있는 뼈는 ◆ 표시 |
| Add Key (additive layer tracks) | **키 추가 (K)** | 원본 클립 키는 그대로, `.animedit`의 **가산 레이어**에 저장 |
| Layer weight / mute | 레이어 `-` `+` (10%씩)·**뮤트**·**+레이어** | 레이어는 순서대로 쌓임 |
| Bake to new animation | **새 클립으로 굽기** | `Anim/<모델>_<클립>_Edited.anim`, 30 fps, 클립 목록에 바로 나옴 |
| Anim Montage | `.montage` (**새 몽타주**) | 클립 하나(또는 그 일부 `start`/`end`) |
| Montage Section / 링크 | **+섹션**, **섹션 반복**, `next` | `next` 없음 = 그 섹션 뒤에 몽타주 끝 |
| Slot (DefaultSlot, UpperBody) | `slot` + `fromBone` 본 마스크 | 같은 슬롯의 새 몽타주는 이전 것을 끊음(interrupted) |
| Blend In / Blend Out / Play Rate | `blendIn`·`blendOut`·`rate` | 자동 블렌드 아웃: 끝나기 `blendOut`초 전에 시작해 끝에서 0 |
| `Montage_Play` / `Montage_Stop` / `Montage_JumpToSection` / `Montage_SetNextSection` | C# `PlayMontage(montage, rate, section)` / `StopMontage(blendOut)` / `JumpToSection(name)` / `SetNextSection(a, b)` | `IsPlayingMontage()`, `CurrentMontage()`, `CurrentSection()` |
| OnMontageBlendingOut / OnMontageEnded | `void OnMontageBlendingOut(string montage, bool interrupted)` / `void OnMontageEnded(string montage, bool interrupted)` | Behaviour에 쓰면 불림 |
| Anim Notify (PlaySound, PlayParticleEffect) | 점 노티파이 `sound`·`effect` (**+소리**, **+이펙트**) | 뼈 위치에서 재생 |
| Custom Anim Notify / AnimNotify_ 이벤트 | `event` 노티파이 (**+이벤트**) | 그 이름의 C# 메서드 + `OnAnimationEvent(name)` |
| Anim Notify State (Begin/Tick/End) | 구간 노티파이 (**+스테이트**, **점/구간**) | `dur` > 0 |
| AnimNotifyState_Trail / TimedParticleEffect | `effect` 구간 | 뼈를 따라 반복 재생, End에 멈춤 |
| 히트 판정 창 (커스텀 NotifyState) | `window` 구간 | C# `animator.IsNotifyStateActive("HitWindow")` |
| UAnimNotifyState 상속 C++/BP | C# `class X : AnimNotifyState` (`NotifyBegin`/`NotifyTick(dt)`/`NotifyEnd`) | `event` 구간의 이름 = 클래스 이름 |

### 편집기 사용법 (언리얼식 배치, 2026-12-31 모드로 나눔)

**Animation** 워크스페이스 탭을 고르면 도킹 배치가 애니메이션용으로 바뀌고, 다른 탭으로 가면 레벨 배치·선택·카메라가 돌아옵니다(저장해 둔 레벨 배치는 건드리지 않습니다). 안에서는 **모드 네 가지**를 바꿔 가며 쓰고, 모드마다 필요한 창만 보입니다. 모드 전환은 뷰 위 도구줄 맨 앞(좁으면 드롭다운 하나)에 있습니다. 클립·몽타주·애님 그래프를 Assets에서 열면 그것을 고치는 모드로 저절로 바뀝니다.

| 모드 | 왼쪽 | 가운데 | 오른쪽 |
|---|---|---|---|
| **스켈레톤** | 뼈 목록 + 검색 | 미리보기 (모든 뼈 표시, 기본 자세) | Details: 고른 뼈 (부모·자식, **Ragdoll** 몸체, **IK** 역할 지정·Foot/Hand IK) |
| **애니메이션** | 뼈 목록 | 미리보기 위, **Timeline** 아래 | Details 위, **Assets** 아래 (클립·몽타주·애님 그래프, 검색, 누르면 열림) |
| **몽타주** | 뼈 목록 | 같음 (타임라인에 **Section** 줄) | 같음 |
| **애님 그래프** | 미리보기 위 / **내 그래프** 아래 | 그래프 캔버스 (타임라인 없음) | Details: 고른 것만 |

- **도구줄 한 줄**(뷰 위): 모드 전환 · **표시** 메뉴 · 회전(E)/이동(W). **표시**: 뼈 전체 · 충돌 몸체(래그돌) · IK 체인과 목표 · 각도 글자 · 통계. 기본은 고른 뼈와 기즈모만 보이고, 화면 위 안내문(Scene 도구줄·통계 칩·조작 안내)은 겹치지 않게 숨습니다.
- **타임라인 머리줄**: 이전 프레임 · 재생/정지(Space) · 다음 프레임 · 시간 · 키 추가(K) · 키 삭제 · 레이어 드롭다운(고르기·추가, 가중치, 뮤트, 새 클립으로 굽기) · **+ 트랙**. 자리가 모자라면 남는 것은 **»** 메뉴로 갑니다.
- **접고 펴는 묶음**: **Section**(몽타주), **Key**(고른 뼈의 키: 머리줄에 모든 레이어, 펴면 레이어마다 한 줄), **Notify**(트랙들). 묶음 이름을 누르면 접힙니다. 아이콘마다 한국어 툴팁.
- **애님 그래프 모드**: 왼쪽 위 미리보기는 **그래프를 실제로 돌립니다**(캐릭터 복사본에 그래프만 적용). 변수 값은 Details에서 미리보기용으로 바꿔 봅니다(저장되지 않음). 왼쪽 아래 **내 그래프**는 AnimGraph(노드 목록), 상태 머신, 변수 세 묶음이고 묶음마다 **+**(노드 메뉴, 새 상태 머신, 변수 종류 메뉴)가 있습니다. 변수를 고르면 Details에서 이름(규칙과 노드의 이름도 따라 바뀜)·미리보기 값·삭제. 상태 머신은 두 번 클릭해 들어가고 위 경로 `AnimGraph > Locomotion`을 누르면 돌아갑니다.

- **노티파이 추가**: 트랙을 오른쪽 클릭 → "노티파이 추가…"(소리·이펙트·이벤트) 또는 "노티파이 스테이트 추가…"(궤적 이펙트·반복 소리·판정 창·사용자 C# 클래스). 노티파이 위에서 오른쪽 클릭하면 삭제·점/구간 바꾸기도 있습니다. **+ 트랙**으로 트랙을 더하고, 트랙 이름은 Details에서 바꿉니다.
- **편집**: 노티파이를 끌어 옮기고, 구간의 양 끝을 끌어 길이를 바꿉니다. 고른 것은 밝게 테두리. 겹치는 구간은 자동으로 아래 줄로 쌓입니다. Delete는 고른 노티파이·섹션(없으면 키)을 지웁니다.
- **타임라인 보기**: Ctrl+휠 = 확대/축소(포인터 기준), Shift+휠 = 좌우 이동, 휠 = 트랙 위아래. 섹션 줄 오른쪽 클릭 = 섹션 추가·반복·삭제, 키 줄 오른쪽 클릭 = 키 추가·삭제.
- **플레이 중**: 타임라인의 재생 위치가 실제 몽타주 위치를 따라가고, 지금 활성인 노티파이 스테이트가 밝게 표시됩니다(편집은 멈춤).
- 화면 글: 엔진 용어(Notify·Montage·Section·Key, Details의 필드 이름)는 영어, 버튼·메뉴·메시지는 한국어, 툴팁 첫 줄에 한국어 이름(U12).

### 파일 형식

```jsonc
// Anim/Hero_Idle.animedit — 클립 위의 가산 레이어와 노티파이 (원본 클립은 안 바뀜)
{"v":1, "model":"Models/Hero.gltf", "clip":"Idle",
 "layers":[{"name":"Layer 1", "weight":1, "mute":false,
            "tracks":[{"bone":"Head", "keys":[{"t":0.5, "pos":[0,0,0], "rot":[0,0.38,0,0.92]}]}]}],
 "notifies":[{"kind":"sound", "t":0.25, "asset":"Audio/Step.wav", "bone":"LeftFoot"},
             {"kind":"window", "t":1.5, "dur":0.5, "name":"Breath"}]}

// Anim/Attack.montage
{"v":1, "model":"Models/Hero.gltf", "clip":"Attack", "start":0, "end":-1,
 "slot":"UpperBody", "fromBone":"Spine", "blendIn":0.2, "blendOut":0.25, "rate":1,
 "sections":[{"name":"Windup", "t":0, "next":"Swing"}, {"name":"Swing", "t":0.4, "next":"Loop"},
             {"name":"Loop", "t":0.9, "next":"Loop"}, {"name":"Recover", "t":1.2}],
 "notifies":[{"kind":"effect", "t":0.4, "dur":0.4, "asset":"Fx/Trail.vfx", "bone":"RightHand"},
             {"kind":"event", "t":0.4, "dur":0.3, "name":"SwordTrail"},
             {"kind":"window", "t":0.45, "dur":0.25, "name":"HitWindow"}]}
```

- 키는 **가산**: 이동은 더하고, 회전은 원본 회전 뒤에 곱합니다(로컬). 키 사이는 선형/구면 보간, 첫 키 앞·끝 키 뒤는 유지. 레이어 가중치 w는 이동 × w, 회전 slerp(1, Δ, w).
- 키 추가는 **보이는 자세 그대로** 저장합니다(그 아래·위 레이어를 고려해 그 레이어에 필요한 값을 계산, 가중치 < 1이면 나눠서).
- `.anim`은 그 모델 스켈레톤의 뼈 이름으로 채널을 가진 클립 파일입니다. 같은 모델의 Animator가 이름으로 재생할 수 있습니다.

### 노티파이 스테이트가 끝나는 때 (견고함)

End는 **반드시** 옵니다. Begin을 받은 것은 정확히 한 번 End를 받습니다.

| 상황 | 동작 |
|---|---|
| 타임라인이 구간 끝을 지남 | End (한 스텝에 통째로 지나간 짧은 구간은 Begin 바로 다음 End) |
| 클립 반복(루프)·섹션 점프·`JumpToSection`·반복 섹션 | 그 시점에 활성인 것 모두 End, 새 위치에서 다시 Begin |
| `StopMontage`, 같은 슬롯의 다른 몽타주(끊김), 블렌드 아웃 중 끊김 | **즉시** 모두 End(그 뒤 블렌드 아웃 동안 새 노티파이 없음), `OnMontageBlendingOut/Ended(…, interrupted=true)` |
| 자연스러운 끝(자동 블렌드 아웃) | 블렌드 아웃 동안 노티파이는 계속, 몽타주가 끝날 때 남은 것 End |
| 상태 머신이 다른 클립으로 전환 | 이전 클립의 활성 구간 End |
| 오브젝트·Animator 삭제, 플레이 정지 | 모두 End(C# 스크립트가 살아 있을 때 먼저), 반복 소리·이펙트 정지 |
| 문서를 편집기에서 고침(플레이 중) | 활성인 것 End 후 새 내용으로 계속 |

블렌드 스페이스·크로스페이드 중에는 **가장 무거운 클립**의 노티파이만 불립니다(언리얼의 기본과 같음).

### C# 예

```csharp
public class Fighter : Behaviour {
  Animator anim;
  void Start() => anim = Get<Animator>();
  void Update() {
    if (Input.Pressed("Fire")) anim.PlayMontage("Anim/Attack.montage", 1f, "");
    if (anim.IsNotifyStateActive("HitWindow")) { /* 타격 판정 */ }
  }
  void OnMontageEnded(string montage, bool interrupted) => Debug.Log($"{montage} 끝 (끊김 {interrupted})");
}

public class SwordTrail : AnimNotifyState {            // event 구간 "SwordTrail"
  public override void NotifyBegin() => Debug.Log($"{gameObject.Name}: 궤적 켬 {Duration} s");
  public override void NotifyTick(float dt) { }
  public override void NotifyEnd() => Debug.Log("궤적 끔");  // 끊겨도 반드시 옴
}
```

### 검사

- 단위 테스트 `Tests/AnimEditTests.cpp`: 레이어 평가(보간·가중치·뮤트·키 계산·굽기·파일 왕복), 노티파이 타이밍(점·구간·한 스텝 통과·루프), 몽타주 섹션(연속·반복·점프·자동 블렌드 아웃·Stop·끊김), 시스템(편집된 클립 재생, 슬롯 위 몽타주, 끊김·정지 때 End, `animasset` Undo).
- `BDG_ANIMEDIT_TEST`(CI, UI 배율 1과 2.5): 뷰포트에서 Head 관절 클릭 → 회전 기즈모 끌기 → 키 추가 버튼(좁으면 ») → Undo/Redo, Wave로 몽타주·반복 섹션·노티파이 4개(소리는 트랙 오른쪽 클릭 메뉴로), 겹친 구간이 다른 줄, 잘린 것 없음, 플레이(C# `PlayMontage`) → 구간 Begin·소리·이펙트·C# `SwordTrail` → `StopMontage`로 끊어도 모두 End.

**남은 것**: 몽타주에 클립 여러 개(세그먼트), 몽타주 루트 모션, 커브(Anim Curve)·싱크 마커, 브랜칭 포인트, 노티파이 트리거 가중치 임계값, 빌드한 게임(플레이어)에서 `.montage`/`.animedit` 읽기 확인.

---

## 애니메이션 그래프 편집기 (7-1, 2026-12-11)

언리얼 **Animation Blueprint**(AnimGraph + 상태 머신)처럼 `.animgraph`를 그림으로 편집합니다. 코드: `Anim/AnimGraph.*`(형식·런타임), `Anim/AnimationSystem.*`(포즈 그래프 평가), `Runtime/AnimGraphEditor.*`(편집기). 노드·핀·선 그리기는 레인 E의 공용 모듈 `Runtime/NodeStyle.*`을 씁니다(종류별 머리 띠 색, 핀은 상자 안, 부드러운 곡선 선, 선택·실행 표시). 노드 글자가 말줄임으로 잘리지 않는지는 `Fits`가 확인합니다. 노드를 더할 때 그 자리에 있던 노드(Output 포함)는 오른쪽으로 밀려 겹치지 않고(되돌리기 한 번), 이미 겹쳐 저장된 파일은 그대로 열리며 도구줄의 **정렬**이 한 번에 왼쪽에서 오른쪽으로 펴 줍니다. 오른쪽 아래로 거꾸로 가는 선은 노드 밑으로 돌아갑니다. `Fits`는 노드끼리 겹침 0도 확인합니다.

### 언리얼 이름 대응표

| 언리얼 | 비둘기 | 비고 |
|---|---|---|
| Animation Blueprint 편집기 | Animation 워크스페이스의 **애님 그래프 모드** (미리보기 · 내 그래프 · 캔버스 · Details) | 도구줄의 그래프 메뉴 또는 Assets의 애님 그래프 (+ 로 새로 만들기, 고른 캐릭터의 Animator에 바로 연결) |
| AnimGraph | `"pose"` 노드 목록 (없으면 첫 상태 머신 + `layers`, 예전 그대로) | 노드를 끌어 옮기고, 출력 핀 → 입력 핀으로 선, 오른쪽 클릭 = 검색 메뉴 |
| State Machine 노드 | `StateMachine` | 두 번 클릭하면 열림, 경로 표시줄 `AnimGraph > Locomotion` |
| Blend Poses by bool / by int | `BlendBool` / `BlendInt` | `var`, `blend`(바뀔 때 섞는 초) |
| Layered blend per bone | `LayeredBlend` | `fromBone`/`bones`, `weight`(숫자 또는 파라미터), `mode` additive |
| Slot (DefaultSlot, UpperBody) | `Slot` 노드, 또는 상태의 `"slot"` | 그 슬롯의 몽타주가 그 자리에서 섞임 (그래프에 없는 슬롯은 마지막에) |
| Two Bone IK / Look At | `TwoBoneIK` / `LookAt` | `bone`, `target`(장면 오브젝트), `alpha` |
| Output Pose | `Output` | 그래프에 하나 |
| State (Sequence Player / Blend Space) | 상태의 `play` / `blendSpace` | |
| State Machine 안의 상태 머신 | 상태의 `"machine"` | 그 머신의 포즈를 씀, 두 번 클릭하면 열림 |
| Conduit | `"conduit":true` | 들어오는 순간 자기 전환 규칙으로 목적지를 정함 (모두 거짓이면 그 전환은 안 일어남) |
| Entry | 진입 상태 (초록 Entry 표시) | 오른쪽 클릭 → "진입 상태로" |
| Transition Rule | `when`: `Speed > 1 && !Jump`, 트리거 이름 | 트리거는 그 전환이 일어날 때만 소비 |
| Time Remaining (ratio) | `timeRemaining`(초) / `exitTime`(비율) | |
| Automatic Rule Based on Sequence Player | `"auto":true` | 남은 시간 ≤ 섞는 시간 |
| Blend Duration / Blend Logic(Standard, 커브) | `blend`, `"curve":"ease"` | |
| Any State | `"from":"*"` (캔버스에 Any State) | |
| AnimBP Variables | **내 그래프의 변수** (실수·정수·참거짓·트리거) | C# `Animator.SetFloat/SetInteger/SetBool/SetTrigger`, Lua `go:Get("Animator"):SetFloat("Speed", 3)`, 그래프 `Animator.SetFloat` 노드 |
| AnimBP 디버깅 (활성 상태 강조) | 플레이 중 캔버스 | 지금 상태(주황 + 진행 막대), 들어가는 상태, 타는 전환(굵은 선 + 섞기 진행), BlendBool의 True 비율, Details의 파라미터 값 |

### 편집기

- **도구줄 한 줄**: 그래프 드롭다운 · `AnimGraph` / `> 머신 이름` 경로 · **+ 상태**/**+ 노드** · 맞춤(F) · 자리가 모자라면 **»**.
- **상태 머신**: 오른쪽 클릭 → 상태 추가 · 컨듀잇 추가 · 상태 머신 상태; 상태의 **가장자리에서 끌어** 다른 상태에 놓으면 전환; 전환 가운데 동그라미를 누르면 Details에 규칙(Rule)·Blend·Curve·Time Remaining·Exit Time·Automatic. 상태를 끌어 옮기면 위치가 파일에 저장(`x`,`y`).
- **Details**: 고른 상태(Name·Clip·Machine·Loop·Speed·Slot), 전환, 노드(종류별 칸), 변수(이름·미리보기 값), 아무것도 안 고르면 그래프 요약. 변수 목록은 **내 그래프**(왼쪽 아래)에 있고 플레이 중에는 실시간 값이 거기 보입니다.
- 휠 = 확대/축소, 빈 곳 끌기·오른쪽 끌기 = 이동, Delete = 고른 것 삭제. 모든 편집은 `animasset` 명령 하나(Ctrl+Z), 엔진이 읽지 못하는 그래프는 저장하지 않고 이유를 보여 줌.

### 평가와 메모리

- 머신마다 런타임 하나(포즈 그래프가 있으면 모든 머신), 매 프레임 모두 갱신.
- 포즈 노드는 입력부터 재귀로 평가하고, 섞기 가중치는 한 프레임에 한 번만 움직입니다.
- **프레임당 힙 할당 0**: 포즈·샘플 목록은 캐릭터마다 재사용(스택처럼 빌려 씀), 실시간 표시 문자열도 용량을 재사용. 단위 테스트가 데운 뒤 240 프레임 동안 `operator new` 호출 0을 확인합니다(전환·블렌드·레이어 포함). 워커 스레드 평가는 아직 없음(같은 스레드).

### 3인칭 템플릿

`Locomotion`: Move(Idle·Walk·Run 블렌드 스페이스) ↔ Strafe, 아무 상태 → **JumpStart**(Jump 트리거) → **JumpLoop**(자동) → **JumpLand**(Grounded) → Move(자동, 이즈). 포즈 그래프: Locomotion → Wave 레이어(RightUpperArm, Wave 파라미터) → Lean 더하기 레이어(Spine) → **UpperBody 슬롯**(몽타주) → Output. 생성 휴머노이드에 JumpStart/JumpLoop/JumpLand 클립이 추가되었고, `ThirdPersonController`가 `Grounded`를 넣습니다.

### 검사

- 단위 테스트 `Tests/AnimGraphTests.cpp`: 전환 규칙(조건·컨듀잇·남은 시간·자동·트리거 소비/대기), 섞기 시간과 곡선(선형·이즈), 파일 왕복과 잘못된 그래프 거부, 포즈 그래프(뼈 기준 레이어·BlendBool 시간·머신 상태)와 할당 0.
- `BDG_ANIMMODES_TEST`(CI, UI 배율 1과 1.6667, 레인 C 모드 개편): 스켈레톤 · 애니메이션 · 몽타주 · 애님 그래프 모드마다 도킹 배치에 그 모드의 창만 있는지(`FindLeaf`), 도구줄·타임라인 머리줄·목록이 잘리지 않는지(`Fits`), 모드 칩(좁으면 드롭다운) 클릭, Assets에서 클립 클릭으로 열기, 새 몽타주가 몽타주 모드로 바꾸기, 애님 그래프 모드에서 **내 그래프**의 행(머신·변수·+)과 변수 고르기, 미리보기에 준 Speed 값이 상태 머신을 Run으로 움직이는지. `BDG_ANIMMODES_SHOT=1|4|2|3`은 그 모드(스켈레톤·애니메이션·몽타주·애님 그래프)에서 스크린숏용으로 멈춤.
- `BDG_ANIMGRAPH_TEST`(CI, UI 배율 1과 2.5): 그래프 메뉴로 새로 만들기 → 머신 열기 → 캔버스 메뉴로 상태 2개 → 가장자리 끌기로 전환 → 규칙 → 플레이(Speed 1: 0.25 s 섞기 가중치 확인, 캔버스가 실행 중 상태 표시 → Speed 4: Run → Stop 트리거: Idle, 트리거 소비). `BDG_ANIMGRAPH_SHOT=1`은 스크린숏용으로 멈춤.

**남은 것**: 워커 스레드 평가, 블렌드 스페이스 편집 화면(지금은 파일), 상태 안 포즈 그래프(지금은 클립·블렌드·머신·슬롯), 동기 그룹, 캐시 포즈 노드.

## IK·래그돌·스프링 본 (7-1b 둘째 부분, 2026-12-11)

첫 부분(`AnimatorIK`, `Ragdoll.Activate`) 위에 그래프 IK 노드, 경사에 맞춘 발, 래그돌 섞기·히트 반응·뼈별 설정, 스프링 본을 더했습니다.

### 언리얼 이름 대응표

| 비둘기 | 언리얼 | 유니티 |
|---|---|---|
| 포즈 노드 `TwoBoneIK` · `LookAt` · `Fabrik` · `FootPlacement` | Two Bone IK · Look At · FABRIK · Foot Placement (Control Rig) | Animation Rigging (Two Bone IK, Multi-Aim, Chain IK) |
| IK 노드 `"alpha"`: 숫자 · 변수 · `"curve:이름"` | Alpha (Bool/Float/Curve) | Rig weight |
| `.animedit`의 `curves` (클립 커브) | Anim Curve | Animation Curve (clip) |
| `Ragdoll` 컴포넌트 + 뼈별 `bones` | Physics Asset (PhAT) | Ragdoll Wizard |
| `Ragdoll.BlendTo` · `Hit` | Physical Animation 가중치 · Set All Bodies Below Simulate Physics | — |
| `SpringBones` | AnimDynamics / Spring Controller | Spring Bone (VRM) / Dynamic Bone |

### 그래프 IK 노드

```json
{"id":"tail", "op":"Fabrik", "in":"look", "bone":"Tail4", "length":4, "target":"ball", "alpha":"curve:TailReach"},
{"id":"feet", "op":"FootPlacement", "in":"tail", "bones":["LeftFoot","RightFoot"], "maxStep":0.45, "maxAngle":35, "alpha":"FootIK"}
```

- **Fabrik**: `bone`이 체인 끝, `length`가 끝을 포함한 뼈 수, `target`은 씬 오브젝트.
- **FootPlacement**: 발밑 물리 레이캐스트 → 발을 지면에(클립이 든 발 높이는 그대로), 낮은 발 쪽으로 골반 내림, 디딘 발을 지면 법선에 맞춰 기울임(`maxAngle`까지), 모두 부드럽게. `AnimatorIK.footIK`와 같은 코드(`AnimationSystem::FootPlace`).
- 모든 IK 노드의 `alpha`는 숫자, 그래프 변수(C#·Lua·그래프에서 설정), 또는 `curve:이름` — 재생 중인 클립의 `.animedit`에 있는 float 커브(`"curves":[{"name":"FootIK","keys":[[0,1],[0.4,0],[1,1]]}]`, 선형, 섞이는 클립은 가중치대로).
- 애니메이션 그래프 편집기 메뉴: **FABRIK 체인**, **발 디딤 (경사·계단)**. Details에서 뼈·목표·길이·Max Step·Max Tilt·Alpha.
- `AnimatorIK`에도 `alignFeet`(기본 켬)·`maxFootTilt`(35°), 실행 중 값 `liveLeftTilt`·`liveRightTilt`.

### 래그돌

- **자동 생성**: 스킨 뼈마다 캡슐(뼈 → 첫 스킨 자식, 끝 뼈는 짧게), 가장 가까운 시뮬레이션 조상과 스윙/트위스트 관절, 질량은 뼈 길이 비율 (`Anim/RagdollSetup.*`).
- **뼈별 설정** `Ragdoll.bones`: `enabled`(끄면 부모 바디를 따라감), `radius`(0 = 자동), `swing`·`twist`(-1 = 래그돌 기본값), `weight`(섞일 때 물리 비중). 애니메이션 편집기에서 뼈를 고르면 Details의 **Ragdoll** 칸에서 고칩니다(**뼈 설정 만들기**가 자동 값으로 채움: 손가락·발가락은 끔, 머리·척추·무릎·팔꿈치는 알맞은 한계). 모두 되돌리기 가능한 `set`.
- **섞기**: `Enable()`·`Disable()`은 `blendTime`(기본 0.2 s) 동안 애니메이션 ↔ 물리 가중치를 옮김, `BlendTo(weight, seconds)`는 그 사이 어디든. 가중치 0이 되면 바디를 지움.
- **히트 반응** `Hit(bone, impulse)`: `hitRoot`(기본 Spine)와 그 아래만 물리, 나머지 바디는 키네마틱으로 애니메이션 포즈를 따라감(`PhysicsWorld::DriveRagdollBone`). 맞은 뼈에 충격량, `hitWeight`까지 빠르게 섞고 `hitTime` 뒤 애니메이션으로 돌아감. 히트 중 `Enable()`이면 전신 래그돌로.
- **API** (C#·Lua·그래프 같은 이름):

```csharp
Ragdoll.Enable(enemy);                 // 죽음: 물리로 섞여 쓰러짐
Ragdoll.BlendTo(enemy, 0.5f, 0.3f);    // 반쯤 늘어짐
Ragdoll.Disable(enemy);                // 애니메이션으로
Ragdoll.Hit(enemy, "Spine2", dir * 40); // 히트 반응
```

```lua
Ragdoll.Enable(self.gameObject)
```

그래프: `Api.Ragdoll.Enable` · `Disable` · `BlendTo` · `Hit` (요청 `ragdoll.enable` · `ragdoll.disable` · `ragdoll.blend` · `ragdoll.hit`). 실행 중 값: `liveWeight`, `liveSpeed`(가장 빠른 바디), `liveBodies`, `livePartial`.

### 스프링 본

`SpringBones` 컴포넌트(추가 메뉴 "애니메이션"): `chains`(루트 뼈, 길이, `stiffness` 1/s², `damping` 1/s, `gravity` g 비율, `radius`), `colliders`(뼈 기준 구/캡슐), `weight`. 루트 아래 뼈마다 월드 공간 입자가 애니메이션 위치로 당겨지고(강성) 느려지고(감쇠) 아래로 처짐(중력), 뼈 길이 유지, 콜라이더 밖으로. **고정 1/120 s 단계**(남은 시간은 다음 프레임으로, 한 프레임 최대 0.25 s)라 30·60·144 fps와 들쭉날쭉한 프레임에서 같은 움직임. 순간이동(2 m 넘게)하면 포즈에서 다시 시작. IK 뒤, 래그돌 앞에 적용.

### 3인칭 템플릿

Hero에 `Ragdoll`과 `AnimatorIK.alignFeet`. **K**(패드 X)로 쓰러짐(`Ragdoll.Enable`) · 다시 누르면 일어남(`Disable`), 쓰러진 동안은 이동·점프 안 함.

### 검사

- 단위 테스트 `Tests/PhysAnimTests.cpp`: 닿지 않는 목표에서 다리·팔이 곧게(뼈 길이 유지, FABRIK 오차 = 못 닿은 거리), 래그돌 자동 설정·뼈 끄기·한계·가중치·히트용 키네마틱 바디, 스프링 본이 30/60/144 fps·무작위 dt에서 같고 멈추며 NaN 없음, 커브와 새 노드 파일 왕복.
- `BDG_PHYSANIM_TEST`(CI, UI 배율 1과 좁은 배율): 12° 경사 위 캐릭터(두 발이 경사면에, 12° 기울어짐), 버스로 쓴 뼈별 설정(손 끔), Lua `Ragdoll.Enable`로 쓰러져 멈춤, 옆으로 미끄러지는 캐릭터의 팔 스프링이 흔들리고 멈춤 → `physanim test: feet=1 tilt=1 setup=1 ragdoll=1 settle=1 spring=1 springsettle=1`. 스크린숏 `shots/ik/1.png`.
- `BDG_THIRDPERSON_TEST`에 `die=1`(K로 래그돌).

**남은 것**: 래그돌 바디·관절을 뷰포트에 겹쳐 그리기, 래그돌 자기 충돌 옵션, 액티브 래그돌(모터), 일어나기, 스프링 본 편집 화면(지금은 Inspector 목록), 그래프 노드 목표를 본/소켓으로, CCD 솔버, Box2D 레이캐스트.

## 손 IK와 리그 보기 (애니메이션 보강, 2026-12)

7-1b가 이미 한 것(히트 반응용 부분 래그돌 `Hit(bone, impulse)`, 섞기 `BlendTo`, 손 뻗기 `reachTarget`, 발 IK)은 그대로 두고, 빠져 있던 두 가지를 더했습니다.

**손 IK (`AnimatorIK.handIK`)** — 문고리·벽·사다리 같은 곳에 손을 붙입니다. 손마다:

- **손잡이** (`leftHandle`·`rightHandle`, 장면 오브젝트): 팔이 닿는 거리 안에 들어오면 손이 그 오브젝트로 갑니다. 닿는 거리 끝(팔 길이의 110%)에서 25% 구간 동안 서서히 켜지고 꺼집니다.
- **벽** (`wallHands`, 기본 켬): 어깨에서 몸의 앞쪽(+Z)으로 물리 레이캐스트(`handReach`, 0 = 팔 길이)를 쏴서 맞은 면에 손을 `handOffset`(3 cm) 띄워 붙입니다. 가까울수록 강해지고 멀어지면 꺼집니다.
- 처음 붙을 때는 그 자리로 바로 가고(튀지 않게 가중치가 0에서 올라옵니다), 그 뒤에는 부드럽게 따라갑니다. `handWeight`로 전체 세기를 정하고, 실행 중 값 `liveLeftHand`·`liveRightHand`(0~1)로 확인합니다.
- **관절 한계**: `elbowMin`(15°)·`kneeMin`(12°) — 팔꿈치·무릎의 두 뼈 사이 각이 이보다 접히지 않습니다. 목표가 너무 가까우면 손이 목표에 못 미칩니다. 손 IK·손 뻗기·발 IK 모두 적용됩니다(`TwoBoneIK`의 `minBend`·`maxBend`).
- 아직 안 한 것: 손바닥 방향을 면의 법선에 맞추기, 그래프 포즈 노드 `HandPlacement`(발 디딤 노드처럼), 사다리 가로대 찾기.

**리그 보기 (Animation 편집기)** — 뷰포트 도구줄의 **리그** 버튼(기본 켬)이 모델 위에 겹쳐 그립니다:
- 오브젝트의 `AnimatorIK`가 푸는 체인: 발(초록), 손·손 뻗기(주황), 시선(보라), FABRIK 체인(파랑)을 뼈를 따라 굵은 선으로, 끝에 이름표, 팔꿈치·무릎에 한계 각(`≥15°`)을 씁니다.
- 목표(손잡이·뻗기 목표·시선·체인 목표 오브젝트)는 고리와 이름표로 표시합니다. 목표 오브젝트는 Scene 뷰의 기즈모로 끌어 옮깁니다.
- `Ragdoll`이 있으면 지금 포즈로 만들 몸체(캡슐)와 관절(점)을 붉게 그립니다.
- 아래에 "리그: IK 체인 n · 목표 n · 래그돌 몸체 n" 한 줄.
- 한 줄에 못 들어가면 "»" 메뉴에 "리그 보기"가 들어갑니다.

시험: 단위 테스트 `hand IK`(`Tests/IKTests.cpp`: 팔꿈치 한계, 벽에 붙기·거리 멀어지면 풀림·손잡이·끄기), `BDG_ANIMEDIT_TEST`의 `rig=1`(두 배율), `BDG_PHYSANIM_TEST`는 그대로 통과(발 IK 값이 같습니다).

## 구현 현황: 표정(모프 타깃, ANIM-8)

glTF의 블렌드 셰이프(모프 타깃)를 읽어 웨이트로 모양을 바꿉니다. 스킨이 있는 모델에서는 모프를 먼저 적용하고 그 위에 스키닝을 하므로(glTF 규격과 같다) 얼굴 리그에 그대로 쓸 수 있습니다. FBX(ufbx)의 블렌드 셰이프도 같은 방식으로 읽습니다.

- **가져오기**: 타깃마다 꼭짓점별 위치 변화(와 있으면 노멀 변화)를 읽는다. 타깃 이름은 mesh의 `extras.targetNames`(없으면 `Target0`...), 시작 웨이트는 mesh의 `weights`다. 메시가 여럿이어도 **이름이 같은 타깃은 웨이트 하나를 같이 쓴다**(ARKit 식 얼굴: 머리·이빨·눈이 같은 52개 이름). 꼭짓점 최적화(meshoptimizer)는 모프 변화량이 다른 꼭짓점을 합치지 않는다.
- **`MorphTargets` 컴포넌트**(MeshRenderer가 있는 오브젝트에): `names`(모델의 타깃 이름, Scene 뷰가 모델에서 채워 준다)와 `values`(웨이트, 같은 순서). Details에는 타깃마다 슬라이더가 나오고(0~1), 드래그하는 동안 그림이 바로 따라가며 손을 떼면 명령 하나(되돌리기 한 번)가 된다.
- **스크립트**: `SetWeight("Smile", 0.7)` / `GetWeight("Smile")`는 다른 Callable처럼 C#, Lua, Graph에서 부른다. `values`는 배열 필드라서 **시퀀서**의 Field 트랙(`MorphTargets.values`, 값 종류 array)으로 키를 찍을 수 있다.
- **클립 애니메이션**: glTF 애니메이션의 weights 채널은 클립의 Weight 채널이 된다(관절 채널과 한 클립). Animator가 재생하면 클립이 움직이는 웨이트만 `MorphTargets`에 쓴다(움직이지 않는 웨이트는 슬라이더 값 그대로). 스킨이 있는 모델에서만 클립을 읽는다.
- **그리기**: CPU에서 모프한 꼭짓점을 오브젝트마다 하나씩 올린다(정적 메시는 꼭짓점 버퍼, 스킨 메시는 스킨 원본 버퍼 — 스키닝 계산 셰이더가 그것을 읽는다). **웨이트가 바뀐 프레임에만** 계산하고 올리므로 모프가 없는 메시는 이전과 같은 경로와 속도이고, 모프가 있어도 웨이트가 그대로면 비용이 없다. 렌더러(Renderer3D)는 건드리지 않는다. **웹**은 계산 셰이더가 없어 스킨 메시를 CPU로 스키닝한다(아래 "웹 스키닝"). 모프는 그 전에 바인드 포즈에 적용되므로 PC와 같은 얼굴 모양이 나온다.
- 검사: `Tests/MorphTests.cpp`(가져오기, 모프 계산, 클립 샘플·블렌드, 컴포넌트)와 에디터 검사 `BDG_MORPH_TEST`(`tools/ci/groups/game.ps1`, 그림에서 읽는다: 파일의 시작 웨이트, 웨이트 0과 1, 정적과 스킨 같음, 되돌리기, 웨이트가 그대로면 올림 0).
- 에디터·PC 게임·웹 비교: `tools/web/check.ps1 -Game morph [-Shot 그림.png]` — 같은 장면(정적 사각형과 스킨 사각형, 모프 웨이트가 다름)을 브라우저와 빌드한 PC 게임이 그려, 그림 차이(0.01 %)와 두 사각형의 상자 크기(`tools/web/boxes.py`, 1280 폭 기준 ±6 px)가 같은지 본다.

## 구현 현황: 웹에서 스킨 캐릭터 (CPU 스키닝)

WebGL2에는 계산 셰이더가 없어서 웹 게임의 스킨 캐릭터가 바인드 포즈로 굳어 있었다. 이제 계산 셰이더가 없는 곳(웹)에서는 CPU가 스키닝한다.

- `Engine/Anim/CpuSkin.{h,cpp}`의 `SkinVerticesCpu`: GPU 스키닝 셰이더와 같은 식(관절 행렬 최대 4개의 선형 혼합, 법선·접선은 혼합한 3×3으로 돌려 다시 정규화, uv와 접선 부호는 그대로). 결과는 오브젝트마다 하나씩 가진 동적 꼭짓점 버퍼에 올라가고, 자세가 바뀐 프레임에만 계산한다. 그림자·반사·속도(모션 벡터) 패스는 같은 버퍼를 그리므로 같은 자세가 나온다.
- 모프와 같이 쓰면 모프한 바인드 포즈 → CPU 스키닝 순서다. `Renderer3D`는 건드리지 않았고 GPU 스키닝 경로(PC)는 그대로다.
- `BDG_CPU_SKIN=1`이면 데스크톱에서도 이 경로를 쓴다(검사용).
- 검사: 단위 테스트 `cpu skinning`(수식), 에디터 `BDG_MORPH_TEST`를 `BDG_CPU_SKIN=1`로도 통과, 그리고 `tools/web/check.ps1 -Game skin`: 같은 자세로 굳힌 캐릭터 3명을 브라우저와 빌드한 PC 게임이 그려 그림 차이(0.03 %)와 캐릭터별 상자가 ±8 px 안에서 같은지 보고, 움직이는 캐릭터 20명(2,400 꼭짓점 × 20)의 웹 프레임 수가 55 fps 이상인지 본다(이 PC, 실제 GPU 크롬: 60 fps).

## 구현 현황: FBX 블렌드 셰이프와 뼈대 없는 모델의 웨이트 애니메이션 (ANIM-8 후속)

- **FBX**: 메시의 블렌드 디포머 채널마다 최종 셰이프(`target_shape`)의 꼭짓점별 위치 변화를 읽는다(FBX의 정점 번호를 삼각형 꼭짓점으로 옮겨서). 채널 이름이 `Mesh.Smile` 꼴이면 점 뒤만 쓰고, 같은 이름은 웨이트 하나를 같이 쓴다. 시작 웨이트는 채널의 DeformPercent(0~100 → 0~1). 중간 셰이프(여러 키 사이를 보간하는 채널)는 최종 셰이프만 쓴다. **노멀**: 셰이프에 노멀 변화가 있으면 그것을 쓰고, 없으면 셰이프를 적용한 면 노멀과 원래 면 노멀의 차이를 삼각형의 세 꼭짓점에 주고 같은 메시 꼭짓점에서 원래 노멀이 비슷한(내적 0.9 초과) 꼭짓점끼리 평균 낸다. 그래서 매끈한 면은 하나로 돌고 하드 에지는 양쪽이 따로 돈다(표정을 바꾸면 음영도 바뀜).
- **클립의 웨이트**: FBX 애니메이션 스택은 관절과 같은 30 fps 표본으로 블렌드 웨이트도 샘플한다(ufbx가 레이어와 곡선을 계산). 바뀌지 않는 웨이트는 키 하나.
- **뼈대가 없는 모델**: 블렌드 셰이프와 애니메이션이 있으면(glTF weights 채널, FBX 스택) 관절 없는 뼈대 기록에 클립을 실어 두고, `Animator`가 그 클립을 재생해 `MorphTargets`의 웨이트를 움직인다. 얼굴만 있는 정적 메시도 표정이 움직인다. 클립이 없는 정적 모델은 이전과 같은 경로다.
- 검사: 단위 테스트 2건(FBX 가져오기와 모프 계산, 뼈대 없는 모델의 클립 샘플)과 `BDG_MORPH_TEST`의 `clip2`(뼈대 없는 glTF + Animator)·`fbx`(이름과 시작 웨이트). 시험용 FBX는 손으로 쓴 ASCII FBX(`Tests/Morph/morph_quad.fbx`)다.

## 측정: 웹 CPU 스키닝, 무거운 캐릭터 20명

`tools/web/check.ps1 -Game skin -Heavy`: 코드로 만든 캐릭터(`tools/web/gen_skin_gltf.py`, `SKIN_COLS=100 SKIN_ROWS=100 SKIN_JOINTS=52`: 꼭짓점 10,000개, 삼각형 19,602개, 관절 52개) 20명이 모두 움직이는 장면. 이 PC(실제 GPU 크롬), 다른 작업이 돌아가는 공유 상태의 값이라 상한이다.

- 웹 프레임: **60 fps**(화면 주사율 상한이라 여유는 이 숫자로 알 수 없다). 같은 자세로 굳힌 캐릭터 3명의 PC 패키지와 웹 그림 차이 0.04 %, 상자 ±8 px 안.
- CPU 스키닝만(단위 테스트가 찍는 값, 네이티브): 20 × 10,000 꼭짓점 × 관절 52개 = **4.75 ms**. wasm은 이보다 느리지만 16.7 ms 안이라, 요청했던 줄이기(화면 밖 건너뛰기, 먼 캐릭터 절반 주기, SIMD)는 **아직 넣지 않았다**. 캐릭터가 더 많아지면 그 순서로 한다(자세가 안 바뀐 캐릭터는 이미 계산하지 않는다).
