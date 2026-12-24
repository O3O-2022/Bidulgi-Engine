# 멀티플레이 (7라운드, 2026-11-26)

> **한눈에 보기** — 서버가 정답을 갖고(서버 권한), 클라이언트는 보간·예측으로 부드럽게 보여 줍니다. `[Replicated]` 값과 `[Server]`·`[Client]`·`[Multicast]` RPC로 맞춥니다.

<img src="../../docs-media/svg/multiplayer.svg" width="100%" alt="리슨 서버와 클라이언트 사이의 스냅샷·복제·RPC 흐름">


목표: **언리얼만큼 쉬운 멀티플레이 게임** — 서버가 정답을 갖고(서버 권한), 클라이언트는 보간·예측으로 부드럽게 보여 줍니다. 코드: `Engine/Net/`(전송·직렬화·복제·Play 옵션), C# `Scripting/Bidulgi.Scripting/Net.cs`.

## 빠르게

1. 장면에 **`GameMode`**(플레이어 프리팹 또는 복사할 오브젝트 이름)와 **`PlayerStart`** 몇 개.
2. 모두에게 보여야 할 오브젝트에 **`NetworkObject`**, 움직이는 것에는 **`NetworkTransform`**.
3. C#:

```csharp
public class Player : Behaviour {
  [Replicated] int score;                        // 서버 -> 모든 클라이언트
  void OnRep_score() => UI.Text("score").text = $"{score}";   // 클라이언트에서 새 값이 오면

  void Update() {
    if (IsOwner) transform.Position += Input.Value<Vector2>("Move").ToXZ() * 5 * Time.deltaTime; // 내 것은 바로 움직임(예측)
    if (IsOwner && Input.Pressed("Fire")) Rpc(nameof(Fire), aim);
  }
  [Server] void Fire(Vector3 aim) { score++; Rpc(nameof(Boom)); }   // 서버에서만, 주인만 부를 수 있음
  [Multicast] void Boom() => Vfx.Play("Spark", transform.Position); // 모두에게
  [Client] void YouWereHit(int damage) { }                          // 그 오브젝트 주인에게만
}
```

4. 에디터 **Play 옆 ▾**: Net Mode(Standalone / Listen Server / Client), Players(1~4), Network(Off / LAN / Internet / Bad). Play하면 나머지 플레이어가 게임 창(프로세스)으로 열리고("Client 1" …), Stop이 모두 닫습니다.

## "멀티플레이 기본" 프로젝트 (N-5)

`bdg new <dir> --multiplayer` (허브 "새 프로젝트"의 **멀티플레이 기본** 켜기). 기본 3D · 기본 2D · 빈 장면 템플릿에 더해지고, 게임 템플릿에는 쓰지 않습니다(멀티플레이 게임은 아레나).

- **프로젝트 설정 → 멀티플레이**: `multiplayer.enabled`, `players`(1~4, 기본 2). 켜져 있으면 프로젝트를 열 때 Play 옵션이 **Listen Server · 2명**이 됩니다 — 에디터가 호스트(Player 0), 클라이언트 창 하나. 옵션이 없는 프로젝트(이전 프로젝트 전부)는 그대로 Standalone이고, 멀티플레이 프로젝트 다음에 연 보통 프로젝트도 Standalone으로 돌아갑니다.
- 장면에 GameMode(`playerPrefab: PlayerProto`, NetworkObject) · PlayerStart 둘 · PlayerProto(NetworkObject + NetworkTransform maxSpeed 8)가 들어가고, C# 스크립트 셋(`Game.csproj`, dotnet으로 빌드)과 입력 `Move`(WASD · 화살표 · 왼쪽 스틱):
  - `NetPlayer` — 주인만 움직임(예측).
  - `GameRules` — `[ServerOnly]`: 입장·퇴장 기록.
  - `PlayerView` — `[ClientOnly]`: 다른 플레이어가 움직이면 `view: Player 0 moved …` 한 번.

### 스크립트 실행 위치 `[ServerOnly]` / `[ClientOnly]`

Behaviour 클래스에 붙이면 그 클래스의 이벤트(Awake … OnDestroy, Update류, RPC, 물리 이벤트)가 다른 곳에서는 하나도 불리지 않습니다. 컴포넌트는 그대로 있어서 장면·복제는 같습니다.

| 어디서 | `[ServerOnly]` | `[ClientOnly]` |
|---|---|---|
| Standalone (혼자 Play) | 돎 | 돎 |
| Listen Server 호스트 | 돎 | 돎 |
| Client | 안 돎 | 돎 |
| Dedicated Server | 돎 | 안 돎 |

언리얼의 `HasAuthority()` 분기·`IsNetMode(NM_DedicatedServer)` 분기를 클래스 하나로 쓰는 셈입니다. 모드는 부를 때마다 확인합니다(클라이언트가 접속한 뒤, `Net.Host`/`Join`/`Leave` 뒤에도 맞음). 표시 없는 클래스는 확인하지 않습니다.

## 아레나 템플릿

`bdg new <dir> --template arena`: 2~4명이 링 위에서 서로 밀어 떨어뜨리는 게임(떨어뜨리면 1점). 서버가 밀기·떨어짐·점수를 정하고([Server] `Push`, `[Replicated] score`), 각자 자기 캐릭터는 바로 움직입니다(예측). 처음 화면의 **로비**(방 만들기 / 참가 버튼 → `Net.Host` / `Net.Join`), 왼쪽 위 **점수판**, 오른쪽 위 **네트워크 통계**(핑·손실·kbit/s, `Net.Stats`), 서버가 세는 `[Replicated] round`. 빌드한 게임을 `--server`로 띄우면 창 없는 전용 서버.

## 넷 모드

| 모드 | 어떻게 |
|---|---|
| Standalone | 네트워크 없음(Players가 2 이상이면 에디터가 Listen Server로) |
| Listen Server | 이 게임이 서버이면서 플레이(호스트 = 플레이어 0) |
| Dedicated Server | 창 없는 서버: 빌드한 게임 `"My Game.exe" --server --port 7777` (60틱, Ctrl+C로 끝) |
| Client | 서버에 접속: `--connect 192.168.0.5:7777`, C# `Net.Join("192.168.0.5")` |

플레이어 exe 옵션: `--server`, `--listen`, `--connect host[:port]`, `--port`, `--name`, `--title`(창 제목), `--log`(로그 파일), `--scene`(시작 장면 대신), `--sim-latency` / `--sim-jitter`(ms), `--sim-loss`(%).

자동 종료(테스트·CI·정해진 시간의 경기): `--quit-after 초`는 **접속한 뒤부터**(클라이언트) / `--expect-players N`명이 모인 뒤부터(서버) / 시작부터(네트워크 없음) 셉니다. 느린 PC(소프트웨어 OpenGL은 시작에 몇 초)가 경기를 일찍 끝내지 않게 하려는 것입니다. `--quit-file 경로`는 그 파일이 생기면 인사하고 나감, `--timeout 초`는 시작부터의 최대 시간(무슨 일이 있어도). `--net-timeout 초`(기본 5): 상대가 이만큼 답이 없으면 끊김으로 봄 — 느린 기계의 테스트에서 길게(에디터 Play 옵션 `timeoutMs`도 같은 값을 클라이언트에 넘김).

## 복제 (어떻게 맞추나)

- **접속**: 클라이언트가 인사(프로토콜 버전, 이름, **콘텐츠 목록**: 팩·모드 이름 + 해시) → 서버가 다르면 이유와 함께 거절, 같으면 플레이어 번호와 **지금 세계 전체**(장면 텍스트)를 보냄 — 늦게 들어와도 지금까지 생긴 것을 모두 받음. GameMode가 그 플레이어의 오브젝트를 PlayerStart에 만들고 주인으로 정함.
- **생성·삭제**(신뢰 채널): 서버에서 NetworkObject가 생기면(`Spawn`, 프리팹) 그 오브젝트의 스냅샷을 보냄 — 에셋·프리팹은 **경로·GUID**로(모드가 에셋을 더해도 밀리는 번호를 쓰지 않음). 지워지면 지움.
- **복제 필드**(신뢰): `BPROPERTY(Replicated)` / C# `[Replicated]` 값이 바뀌면. 클라이언트에서 `OnRep_이름()`(또는 `OnRep_이름(이전 값)`).
- **스냅샷**(비신뢰, 초당 30): NetworkTransform 위치·회전·크기, 클라이언트가 받았다고 알린 스냅샷 대비 **변경분**(1 mm, 회전 32비트). `relevancy`가 있으면 그 플레이어 근처 것만.
- **보간**: 다른 사람 것은 0.1 초 과거를 두 스냅샷 사이로 그림(늦으면 0.25 초까지 이어 가고 멈춤).
- **예측과 재조정**: 내 것(주인 + `ownerPredicted`)은 스크립트가 바로 움직이고, 그 이동을 번호와 함께 서버로(초당 `sendRate`). 서버는 `maxSpeed` 안에서만 받아들이고(순간 이동 치트는 잘림), 스냅샷에 어디까지 반영했는지 알려 줌 → 클라이언트는 서버 위치 + 아직 반영 안 된 이동으로 맞춤.
- **RPC**: `[Server]`(주인만, 서버에서 확인), `[Client]`(서버 → 주인), `[Multicast]`(서버 → 모두 + 서버), `Reliable = false`면 비신뢰. Standalone에서는 그냥 호출.
- **떠남**: 주인이 나가면 그의 오브젝트(`destroyWithOwner`)가 서버·모든 클라이언트에서 사라짐. 서버 이벤트 `OnPlayerJoined(int)` / `OnPlayerLeft(int)`.
- **전송**: ENet(UDP) 신뢰·순서 / 비신뢰 채널, 시간 초과, 흉내(지연·흔들림·손실 — 손실은 ENet 아래에서 버려서 신뢰 채널이 실제로 재전송), 통계(핑·손실·대역폭: C# `Net.Stats`).

## 언리얼 이름 대응

| 언리얼 | 비둘기 엔진 |
|---|---|
| `bReplicates`, Actor | `NetworkObject` |
| `ReplicatedMovement`, CharacterMovement 예측 | `NetworkTransform` (보간 + 주인 예측·재조정) |
| `UPROPERTY(ReplicatedUsing=OnRep_X)` | `[Replicated]` + `OnRep_X()` |
| `UFUNCTION(Server)`, `(Client)`, `(NetMulticast)`, `Reliable` | `[Server]`, `[Client]`, `[Multicast]`, `Reliable =` |
| `HasAuthority()`, `IsLocallyControlled()` | `HasAuthority`, `IsOwner` |
| GameMode `PostLogin` / `Logout`, `APlayerStart` | `OnPlayerJoined` / `OnPlayerLeft`, `PlayerStart` |
| PIE Net Mode / Number of Players / Network Emulation | Play ▾ Net Mode / Players / Network |

## 검사

- 단위 테스트(`Tests/NetTests.cpp`, `NetWorldTests.cpp`): 루프백 전송(손실 속 순서, 지연, 끊김, 시간 초과), 비트·양자화·변경분·보간·예측, 한 프로세스 안 서버 + 클라이언트 2(손실 10 %: 생성, 동기화, 복제 필드, 예측, 치트 잘림, 늦은 참가, relevancy, 생성·삭제, RPC 세 종류와 거절, 다른 콘텐츠 거절, 떠난 플레이어 정리).
- `BDG_NET_TEST`(에디터 + 플레이어 프로세스 2, CI): `net test: spawn=1 sync=1 onrep=1 rpc=1 late=1 left=1`.
- `BDG_MPPROJECT_TEST`(N-5, CI): `bdg new --multiplayer`로 만든 프로젝트 폴더에서 에디터 실행 → 설정만으로 리슨 서버 + 클라이언트 1, 에디터에서 W를 눌러 호스트 플레이어를 움직이면 클라이언트가 봄: `mp project test: option=1 spawn=1 moved=1 seen=1 serveronly=1`. `=plain`(옵션 없는 프로젝트): `plain=1`(Standalone 그대로). 단위 테스트 `Tests/ProjectHubTests.cpp`: 만든 파일·장면·설정, 옵션 없을 때 달라진 것 없음, 게임 템플릿 거절.
- CI 아레나: `bdg new --template arena` → `bdg build` → 빌드한 게임을 전용 서버(`--server`) + 클라이언트 2(`--connect`, 손실 5 %)로 실행: 둘 다 들어오고 서버의 라운드 시간이 복제되고, 나가면 정리.

## 남은 것

LAN 찾기(방 목록), 로비의 IP 입력 칸(글자 입력 위젯이 생기면), 클라이언트 물리(지금은 서버 값이 덮음 — 물리 캐릭터의 예측은 다음), 입력 기반 예측(지금은 이동량 기반), 관심 영역 그리드, 대역폭 우선순위·압축, 서버 이전·재접속, 음성, Lua·Graph 이름.
