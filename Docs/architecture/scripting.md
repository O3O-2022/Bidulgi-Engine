# 스크립팅 (다국어)

> **한눈에 보기** — C#·Lua·Graph(그리고 C++)가 C API 허브를 거쳐 **같은 이름의 API**를 부릅니다. 기다리기(`Wait`)는 게임 시간으로 게임 스레드에서 이어지고, 무거운 일은 워커 잡(`RunOnWorker`, `Jobs`)으로 넘깁니다.

<img src="../../docs-media/svg/scripting.svg" width="100%" alt="언어 세 개가 같은 API를 부르고, 게임 스레드와 워커 잡으로 나뉘어 실행됩니다">


지원 언어는 **그래프, C++, C#, Python, Lua** 다섯 가지입니다 (2026-11-21 확정).
언어마다 손으로 바인딩을 붙이지 않고 **C API 허브 + 자동 생성** 구조로 만듭니다.

> 변경 기록: Rust는 지원 언어에서 뺐습니다. "블루프린트"는 언리얼 용어와 겹치지 않게 **그래프(Graph)**로 이름을 바꿨습니다.

## 구조

```
                 ┌──────── 리플렉션 레지스트리 (단일 진실 공급원) ────────┐
                 │  컴포넌트·API 정의 → 바인딩 코드 자동 생성              │
                 └───────────────────────┬──────────────────────────────┘
                                         ▼
 ┌─────────────────────────── C++ 코어 ───────────────────────────┐
 │                  안정적인 C API (bdg_api.h)                    │
 └──────┬──────────┬──────────┬──────────┬──────────┬─────────────┘
        ▼          ▼          ▼          ▼          ▼
     C++ 모듈     C# (.NET 8)  Lua (Luau)  Python      그래프
     헤더 툴      hostfxr      내장 VM      CPython      레지스터 VM
```

- 코어는 바깥으로 **순수 C 함수만** 노출합니다. 모든 언어가 호출할 수 있는 공통어입니다.
- 언어끼리는 직접 호출하지 않고 **리플렉션 레지스트리와 이벤트 버스**로 소통합니다 → [interop](interop.md)
- 씬에서는 클래스 이름으로 붙이고, 엔진이 파일과 언어를 찾습니다: `"PlayerController":{"speed":6.5}`
- 어느 언어든 **공개 필드 = Inspector 항목 = 씬 JSON 키**입니다.

## 언어별 역할

| 언어 | 주 용도 | 문법 기준 | 게임 빌드에 포함 |
|---|---|---|---|
| **C#** | 메인 게임플레이 (기본 언어) | 유니티 | 모든 플랫폼 |
| **그래프** | 비주얼 스크립팅, 기획자·디자이너용 로직, 애니메이션 그래프 | 언리얼 블루프린트 구조 → [visual-scripting](../features/visual-scripting.md) | 모든 플랫폼 |
| **C++** | 엔진 확장, 고성능 시스템, 네이티브 라이브러리 연결 | 언리얼 매크로 | 모든 플랫폼 |
| **Lua** | 가벼운 로직, 대사·이벤트, 모딩 | 유니티식 메서드 이름 | 모든 플랫폼 |
| **Python** | **AI 에이전트 스크립트**, 에디터 자동화, 에셋 파이프라인, 테스트, 데이터·밸런싱 도구, 빌드 스크립트 | 블렌더 `bpy`식 | 데스크톱 개발 빌드·전용 서버만 (선택) |

### C# — 유니티 방식

AI가 가장 잘 아는 형태라서 기본 언어로 둡니다.

```csharp
public class Goblin : MonoBehaviour
{
    [Range(0, 500)] public float hp = 100;
    public Transform target;
    [HideInInspector] public int combo;

    void Update()
    {
        transform.position = Vector3.MoveTowards(transform.position, target.position, 2 * Time.deltaTime);
    }
    void OnCollisionEnter(Collision c) { }
}
```

- .NET 8을 hostfxr로 호스팅, `AssemblyLoadContext`로 핫 리로드
- `MonoBehaviour`, `transform`, `GetComponent<T>()`, `Time.deltaTime` 등 같은 형태의 API

### 그래프 — 언리얼 블루프린트 구조, 새 이름

언리얼 블루프린트와 같은 구조(이벤트 그래프, 함수, 변수, 디스패처, 인터페이스)를 쓰되, 텍스트로 저장하고 빠른 VM으로 실행합니다.

| 종류 | 파일 | 대응하는 언리얼 개념 |
|---|---|---|
| 그래프 클래스 | `.graph` | Blueprint Class |
| 애니메이션 그래프 | `.animgraph` | Animation Blueprint |
| 씬 그래프 | 씬마다 하나 | Level Blueprint |
| 함수·매크로 라이브러리 | `.graphlib` | Function / Macro Library |

상세: [visual-scripting](../features/visual-scripting.md), 애니메이션: [animation](../features/animation.md)

### C++ — 언리얼 방식

매크로 + 헤더 툴 코드 생성. 접두어는 엔진 이름이 정해지면 확정합니다 (지금 문서의 `B`는 임시).

```cpp
#include "Goblin.generated.h"

BCLASS()
class Goblin : public Behaviour {
    GENERATED_BODY()
public:
    BPROPERTY(Edit, Range = "0,500") float hp = 100;
    BPROPERTY(Edit) Ref<GameObject> target;

    BFUNCTION(Callable) void TakeDamage(float amount);
    void Update(float dt) override;
};
```

- **1.0:** 프로젝트의 C++ 모듈을 엔진과 함께 빌드 (에디터 재시작으로 반영). 성능이 중요한 시스템과 외부 C/C++ 라이브러리 연결에 사용
- **1.0 이후:** DLL 핫 리로드 (언리얼 Live Coding과 비슷한 방식), 플러그인 크래시 격리
- 대량 처리(군집, 파티클 로직, 길찾기)는 C++에서 ECS 쿼리 API로 직접 처리합니다 (Rust가 맡던 역할)

### Lua — Luau 구현

Lua 문법을 그대로 쓰되, 구현은 **Luau**(Lua 5.1 호환, MIT 라이선스)를 씁니다.

- **타입 표기**(선택)가 있어서 AI가 실수를 덜 하고 에러를 미리 잡을 수 있음
- 일반 Lua보다 빠르고, **샌드박스**가 잘 되어 있어 모드 지원에 적합
- 타입을 쓰지 않으면 일반 Lua 코드와 거의 같음
- 메서드 이름은 유니티와 맞춤 (`Update`, `OnTriggerEnter`)

```lua
local Coin = Script {
    value = Export(10),     -- Inspector에 노출
    spin  = Export(90.0),
}

function Coin:Update(dt)
    self.transform:Rotate(0, self.spin * dt, 0)
end

function Coin:OnTriggerEnter(other)
    if other.tag == "Player" then
        Score.Add(self.value)
        self.gameObject:Destroy()
    end
end

return Coin
```

#### 구현 상태 (5-3, 2026-12)

`LuaBehaviour` 컴포넌트(`script` = `.lua`/`.luau` 에셋)가 플레이 모드에서 Luau 스크립트를 돌립니다(`Engine/Scripting/LuaRunner.*`, MIT, FetchContent).

```lua
local Coin = Behaviour {
    spin = 90,                                   -- 값 필드: 인스턴스마다 복사됨
    Update = function(self, dt)
        self.transform.rotation = self.transform.rotation + Vector3(0, self.spin * dt, 0)
    end,
    OnTriggerEnter = function(self, info) Game.Destroy(self.object) end,
}
return Coin
```

- **생명주기**는 C#과 같은 이름: `Awake, OnEnable, Start, Update(dt), FixedUpdate(dt), LateUpdate(dt), OnDisable, OnDestroy, OnCollisionEnter/Exit(info), OnTriggerEnter/Exit(info)`, 핫 리로드 때 `OnReload`.
- **핫 리로드**: 파일이 바뀌면 다음 확인(0.25초)에 새 코드로 바뀌고, 인스턴스의 필드(상태)는 그대로 남고 새 기본 필드만 추가됩니다. 문법 오류면 잘 돌던 코드가 남고 오류만 표시됩니다.
- **샌드박스**(모드 시스템 MOD-3가 그대로 씀): `io`·`os`·`debug`·`require`·`loadstring`·`getfenv/setfenv` 없음, 표준 테이블은 읽기 전용, 스크립트마다 자기 전역 테이블. 호출 하나에 **시간 제한**(`callMs`, 기본 50ms)과 상태 전체에 **메모리 제한**(`memoryBytes`, 기본 64MB): 넘으면 그 호출만 오류로 끝나고 에디터는 계속 돕니다. 모드용으로는 `deniedOps`로 요청 종류(`save.`, `net.` ...)를 더 막을 수 있습니다.
- **오류**는 콘솔에 `경로:줄: 메시지`로(같은 메시지는 한 번만).
- **쉬운 API(5-3b)**는 C#과 같은 이름: `Game.Find/FindAll/Spawn/Destroy/After/Every`, `Audio.Play/SetGroupVolume/GroupVolume/StopAll`, `Physics.Raycast/OverlapSphere`, `Input.Pressed/Released/Down/Value`, `UI.Text/Button/...`, `Vector3`, 물체의 `transform`·`name`·`Get/Has/Call/Children`, 컴포넌트 필드와 함수(`go:Get("Animator"):PlayMontage("Attack", 1, "")`). 모두 C#과 같은 JSON 요청 채널(`ScriptApi.h`)을 지나므로 편집이 명령 버스를 거쳐 Undo·로그가 됩니다. 이름이 어긋나면 CI(`tools/check_api_names.py`)가 실패합니다.
- 타입 정의: `Docs/api/bidulgi.d.luau`(`tools/gen_llms.py`가 컴포넌트와 API에서 생성).

### Python — AI용, 그리고 여러 용도로

Python은 게임 로직의 주 언어가 아니라 **엔진을 다루는 언어**입니다. AI 에이전트가 가장 잘 쓰고, 도구를 만들기 쉬워서 용도를 넓게 열어 둡니다.

| 용도 | 예 |
|---|---|
| **AI 에이전트 스크립트** | 에이전트가 명령 수백 개 대신 짧은 스크립트 하나로 씬을 고침. 실행 전 변경 범위 미리보기, 하나의 Undo 그룹 |
| 에디터 자동화 | 메뉴·버튼 추가, 일괄 작업 (블렌더 `bpy`처럼) |
| 에셋 파이프라인 | 일괄 임포트, 텍스처 변환, 이름 규칙 검사 |
| 테스트 | 플레이 테스트 작성, 결과 분석 |
| 데이터·밸런싱 | TSV 밸런스 표 계산, 시뮬레이션 결과 그래프 |
| 빌드·배포 | 빌드 스크립트, 패치 생성 |
| 게임 실행 (선택) | 데스크톱 개발 빌드에서 프로토타이핑, 전용 서버의 운영 도구. **모바일·웹 빌드에는 넣지 않음** (크기·성능) |

```python
import bidulgi as bd

# AI 에이전트가 쓰는 예: 고블린 10마리를 원형으로 배치하고 결과 확인
with bd.batch("고블린 원형 배치"):            # 하나의 Undo 그룹
    for i in range(10):
        bd.scene.add(f"g{i+4}", prefab="goblin", parent="Enemies",
                     pos=bd.math.circle(i, 10, radius=6))

print(bd.diagnose.budget("forest_01", platform="Android"))
```

- 에디터에 Python 콘솔과 스크립트 패널 내장
- 프로젝트의 `tools/` 폴더 스크립트는 메뉴에 자동 등록
- 외부 패키지(pip)는 프로젝트별 가상 환경에 설치

## 기다리기 — C# `async` (4-6b, 2026-11-25)

Behaviour의 메서드는 `async`로 쓸 수 있습니다. 이벤트 메서드도 됩니다(`async void Start()` 또는 `async Task Start()` — `Task`를 돌려주면 실패가 로그에 남음).

```csharp
public class Door : Behaviour {
  async Task Start() {
    await WaitUntil(() => Find("Player").position.Z > 3); // 매 프레임 Update 뒤에 검사
    await transform.Tween(position: new Vector3(0, 3, 0), seconds: 1);
    await Wait(2);                                       // 게임 시간 2초
    await transform.Tween(position: Vector3.Zero, seconds: 1);
  }
}
```

규칙 (코드: `Scripting/Bidulgi.Scripting/Scheduler.cs`):
- **게임 시간**: `Wait(초)`는 `Time.time`으로 잽니다 — 일시정지 동안 멈추고, 시간 배율이 반영되고, 한 프레임씩 진행도 그대로 따릅니다. `NextFrame()`은 다음 프레임의 Update 뒤, `WaitUntil(조건)`은 매 프레임 Update 뒤에 검사. 어떤 기다림도 시작한 그 프레임 안에서는 끝나지 않습니다.
- **주인 = 시작한 Behaviour**: 이벤트 메서드나 그 이어하기 안에서 시작한 기다림·타이머·트윈은 그 Behaviour에 묶입니다(AsyncLocal로 `await` 너머까지 따라감). 그 Behaviour가 **꺼지거나(disable) 지워지면**(에디터에서 오브젝트 삭제, `Destroy`, 핫 리로드 전 OnDisable) 즉시 취소되고, `await`는 그 자리에서 `OperationCanceledException`을 던집니다 → `catch`·`finally`가 실행되고, 그 예외는 오류로 보고하지 않습니다. 꺼진 Behaviour가 새로 기다리면 바로 취소(무한 반복 방지). 플레이를 멈추면 남은 것은 모두 취소.
- **게임 스레드로 돌아옴**: 스크립팅 `SynchronizationContext`가 이어하기를 모았다가 다음 프레임(Update 직후)에 실행합니다. `await Task.Run(...)` 뒤의 코드도 게임 스레드에서 돌아 엔진 API를 그대로 쓸 수 있습니다. `async void`에서 빠져나온 예외는 프로세스를 끝내지 않고 로그에 남습니다.
- 프레임 순서: 동기화(Awake·OnEnable / OnDisable·OnDestroy) → Start·Update → 이어하기 → 타이머·기다리기·트윈(시작한 순서) → FixedUpdate → LateUpdate.
- 자동 검사 `BDG_AWAIT_TEST=1`(샘플 `AwaitProbe`) → `await test: pause=1 deleted=1 disabled=1 timed=1 self=1 jobs=1 errors=0`.

## 기다리기 — 모든 언어 (4-6b 나머지, 2026-12-11)

같은 이름, 같은 규칙(게임 시간, 시작한 프레임 안에서는 안 끝남, Update 뒤에 이어감, 주인 오브젝트에 묶여 자동 취소):

| | C# | Lua | 그래프 | C++ |
|---|---|---|---|---|
| 초 기다리기 | `await Wait(2)` | `wait(2)` = `Game.Wait(2)` | **Game.Wait** 노드 (언리얼 Delay) | `co_await bdg::Wait(2)` |
| 다음 프레임 | `await NextFrame()` | `nextFrame()` | Game.NextFrame | `co_await bdg::NextFrame()` |
| 조건 | `await WaitUntil(() => open)` | `waitUntil(function() return open end)` | Game.WaitUntil (condition 핀을 매 프레임) | `co_await bdg::WaitUntil([&]{ return open; })` |
| 이벤트 | `await WaitForEvent("Go")` | `waitForEvent("Go")` | Game.WaitForEvent | `co_await bdg::WaitForEvent("Go")` |
| 이벤트 보내기 | `Events.Emit("Go")` | `Events.Emit("Go")` | Events.Emit 노드 | `bdg::EmitEvent("Go")` |
| 워커에서 | `await RunOnWorker(() => FindPath())` | 없음 (아래) | 없음 | `co_await bdg::RunOnWorker([]{ return FindPath(); })` |

- **이벤트 목록은 하나**: 어느 언어에서 보낸 이벤트든 모든 언어의 `WaitForEvent`가 듣습니다(엔진의 `GameTasks`, 요청 `events.emit`·`events.count`). 기다리기 시작한 뒤에 온 것만 셉니다. C# `Events.On` 핸들러는 지금처럼 C#에서 보낸 이벤트만 받습니다.
- **Lua**: 기다리기는 코루틴 안에서만 됩니다. `Start`·`Awake`·`OnEnable`·충돌/트리거·이벤트 메서드는 자동으로 코루틴으로 실행되고, `Update`에서는 `self:StartCoroutine(function() wait(1) ... end)`. `Update`에서 바로 `wait`를 부르면 멈추지 않고 "waits only inside a coroutine" 오류. 취소된 코루틴은 다시 실행되지 않고 버려집니다(Lua에는 finally가 없음). 직접 만든 `coroutine.wrap` 안에서 `wait`를 부르면 그 코루틴은 엔진이 이어 갑니다.
- **그래프**: 기다리는 노드에서 그 실행 줄만 멈추고, 같은 실행의 다른 줄은 계속합니다. 이미 기다리는 노드에 다시 들어오면 무시(언리얼 Delay와 같음) — Update에서 써도 쌓이지 않습니다. 이어갈 때는 `time`·`frame`과 변수는 보이지만, 멈추기 전에 실행된 노드의 결과·이벤트 값(`dt`, `other`)은 없습니다.
- **C++** (`Engine/Tasks/BTask.h`): `bdg::StartTask("g6", []{ return OpenDoor(); })`로 주인을 정해 시작(그 태스크 안에서 시작한 태스크는 주인을 물려받음). 첫 `co_await`까지 바로 실행. 취소 = 그 `co_await` 자리에서 코루틴 프레임을 지움 → 소멸자(RAII)만 실행되고 그 뒤 코드는 실행 안 됨. `BTask`는 손잡이라 버려도 태스크는 계속되고 `Cancel()`로 멈춤. 오브젝트가 지워지면 다음 프레임에, `GameTasks::CancelOwner(id)`·Stop은 바로 취소.
- **취소 시점**: 오브젝트 삭제, Behaviour 끄기(Lua·그래프·C#), 스크립트 핫 리로드(Lua·C#), Stop. 일시정지 중에는 아무것도 진행·취소되지 않습니다(한 프레임 진행 = 1/60초).
- 코드: `Engine/Tasks/GameTasks.*`(시계·주인·이벤트·게임 스레드로 보내기), `BTask.h`, `Scripting/LuaPrelude.cpp`(`__waits`), `Graph/GraphRunner.cpp`(`Pending`), C# `Easy.cs`.

## 언어 사이 상호작용

그래프·애니메이션 그래프를 포함해 언어끼리 부르는 규칙(노출 표시, 타입 매핑, 핸들, 프레임 순서)은 [interop](interop.md)에 정리했습니다.

## 주의할 점

- **디버깅:** 모든 언어를 **DAP**로 연결해 VS Code 하나에서 함께 디버깅. 에디터 안 그래프 디버거도 같은 프로토콜 — C#은 [csharp-debugging](../features/csharp-debugging.md)(4-5, 실행 중인 에디터에 attach)
- **문서:** 리플렉션 정의에서 언어별 API 문서와 예제를 자동 생성
- **AI 혼란 방지:** `scripting.primary`(기본 C#)를 두고, 에이전트는 그 언어로 새 스크립트를 만듦. 새 프로젝트는 C#과 그래프만 켜진 상태로 시작

## 도입 순서

| 단계 | 언어 |
|---|---|
| M1 | C API 설계, 리플렉션, 바인딩 생성기 뼈대, C++ 모듈 빌드 |
| M3 | Python (에이전트 CLI와 함께, 에디터 자동화) |
| M5 | C# (기본 언어) |
| M5.5 | Lua |
| M7.5 | 그래프 VM |
| 1.0 이후 | C++ 핫 리로드, 그래프 AOT, Python 게임 실행(데스크톱) |

---

## 멀티스레드 (2026-11-23)

원칙: **기본은 게임 스레드 하나로 안전하게, 필요할 때 쉽게 병렬로.** 엔진 내부(물리·애니메이션 평가·렌더 준비·에셋 로딩·셰이더 컴파일)는 잡 시스템(enkiTS) 위에서 이미 모든 코어를 씁니다.

### 기본: 게임 스레드
`Update`·이벤트·코루틴(`await Wait`)은 항상 게임 스레드. 잠금 없이 오브젝트를 다뤄도 안전합니다.

### 병렬 API (모든 언어 같은 이름)

| 방법 | C# | C++ | 용도 |
|---|---|---|---|
| 무거운 일 하나 넘기기 | `var p = await RunOnWorker(() => FindPath(a, b));` | `co_await RunOnWorker(...)` | 길찾기, 파일, 절차적 생성. 끝나면 게임 스레드로 복귀 |
| 반복 나누기 | `Jobs.ParallelFor(n, i => pos[i] += vel[i] * dt);` | `bdg::ParallelFor(n, ...)` | 수천 개 계산 |
| 컴포넌트 병렬 Update | `[Parallel] void Update(float dt)` | `BFUNCTION(Parallel)` | 같은 컴포넌트 수천 개 (총알, 군중) |
| 잡 의존성 | `var h = Jobs.Run(A); Jobs.Run(B, after: h);` | 같음 | 순서 있는 파이프라인 |

- **Graph**: 같은 그래프 인스턴스를 자동으로 묶어 병렬 실행(배치 실행), Run On Worker 노드.
- **Lua**: 워커마다 독립 Lua 상태, 데이터는 메시지로 전달.
- **Python**: 에디터 도구용 단일 스레드, 무거운 작업은 백그라운드 작업으로.

### 구현 현황 (4-6c, 2026-12-11)

- **워커 풀**: 코어 수 − 1개 스레드(`Engine/Tasks/Jobs.*`, 새 의존성 없음). 기다리는 게임 스레드도 대기열의 잡을 돕습니다.
  C++ `bdg::Jobs::ParallelFor(n, fn)`·`Jobs::Run(fn, {after...})`·`Jobs::Wait(h)`·`RunOnWorker(fn, then)`(콜백) / `co_await RunOnWorker(fn)`(BTask).
  C# `Jobs.ParallelFor(n, i => ...)`·`Jobs.Run(work, after...)`·`Jobs.Wait(h)`·`await RunOnWorker(...)`(.NET 스레드 풀, 같은 이름).
- **스레드 검사**: 명령 버스(`CommandBus::Execute`: 장면 편집 전부)·스크립트 요청 채널(C#·Lua·그래프의 엔진 API 전부)·기다리기 등록은 게임 스레드에서만. 워커(또는 게임 스레드가 대신 돌리는 잡 코드)에서 부르면 아무것도 바꾸지 않고 실패하며 `game-thread-only API ... called from a worker thread (파일:줄)` 오류를 호출 위치마다 한 번 남깁니다. C#에서는 그 호출이 예외가 됩니다.
- **순서 섞기**: `BDG_JOBS_SHUFFLE=시드`(또는 `Jobs::SetShuffle` / C# `Jobs.Shuffle`)면 `ParallelFor`의 인덱스를 시드로 만든 순서로, 대기열의 잡도 시드 순으로 꺼냅니다. 같은 시드는 같은 순서. CI가 이 모드로 `BDG_TASKS_TEST`를 한 번 더 돌립니다.
- **Lua**: 상태가 하나라 `RunOnWorker`는 없습니다(워커마다 독립 Lua 상태는 나중). 무거운 계산은 C#·C++ 쪽 함수로.
- **아직 없는 것**: `[Parallel] Update`(컴포넌트 병렬 Update)와 그 검사, 프로파일러 스레드 타임라인, 그래프 Run On Worker 노드.
- 검사: 단위 테스트(`Tests/TaskTests.cpp`: 취소·순서·일시정지·잡 결과·의존성·섞기·스레드 검사·Lua·그래프), `BDG_TASKS_TEST`(배율 1·1.6667, 섞기 모드) → `tasks test: lua=1 graph=1 cpp=1 paused=1 cancel=1 event=1 worker=1 threadcheck=1 stopped=1 errors=0`.

### 안전장치

| 장치 | 내용 |
|---|---|
| **스레드 검사** | 워커에서 게임 스레드 전용 API(오브젝트 생성·삭제, Transform 쓰기 등)를 호출하면 크래시 대신 "게임 스레드 전용 API를 워커에서 호출 — 파일·줄" 오류 |
| **읽기 전용 스냅숏** | 워커는 프레임 시작 때 복사된 데이터와 `[ThreadSafe]` 함수만 사용 (애니메이션 그래프와 같은 규칙) |
| **`[Parallel]` 검사** | 병렬 Update 안에서 자기 컴포넌트 밖에 쓰기 → C#·C++ 분석기 경고 + 실행 중 검사(Debug) |
| **순서 섞기 모드** | 디버그 옵션으로 병렬 실행 순서를 무작위로 바꿔 경쟁 조건을 드러냄. CI에서도 실행 |
| **프로파일러** | 스레드 타임라인(코어별), `bdg profile`이 "`[Parallel]`로 바꾸면 3.2 ms 절약" 같은 제안 |