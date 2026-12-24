# 파티클(VFX) 구조 설계 (2026-11-25, E-10)

> 상태: **P-1(2026-11-25)·P-2~P-4(2026-12-24) 구현(아래 "구현 현황")**, P-5(2026-12-24) 구현(커스텀 모듈·그래프 편집 화면·시스템 파라미터). 아래 "결정이 필요한 것" 중 1(모듈 스택)·3(불꽃 먼저)은 P-1이 추천안대로 갔습니다.
> 참고한 공식 문서: Unreal Niagara(시스템·에미터·모듈 스택, Spawn/Update 단계, 파라미터), Unity(Shuriken 모듈, VFX Graph), Godot(GPUParticles3D·ParticleProcessMaterial).

## 목표

- **언리얼 Niagara처럼 쌓아 만드는 구조**(모듈 스택): 처음 쓰는 사람도 위에서 아래로 읽으면 이해되고, AI도 텍스트로 정확히 고칠 수 있게.
- **CPU와 GPU 경로가 같은 에셋을 씀**: 작은 이펙트(불꽃, 먼지, 피격)는 CPU, 대량(비, 눈, 군집 불티)은 GPU. 에셋은 경로를 고르는 칸 하나만 다름.
- **품질 단계·플랫폼 예산과 연결**(3-5, 3-7): 최소 단계에서도 게임이 깨지지 않고, 예산 막대에 파티클 수·비용이 보임.
- **결정성**: 시드가 같으면 같은 결과(리플레이·네트워크·테스트 이미지 비교).

## 구조

```
VfxSystem (.vfx 에셋)          ← 장면에 놓는 단위 (ParticleSystem 컴포넌트가 가리킴)
 ├─ 시스템 파라미터              (사용자 변수: Color, Intensity, Radius … — 코드·Graph에서 바꿈)
 └─ Emitter × N                  (불꽃, 연기, 불티 …)
     ├─ 설정: sim = cpu | gpu, maxParticles, local/world 좌표, bounds, 시드
     ├─ Emitter Spawn  (시작할 때 1번)      : 
     ├─ Emitter Update (프레임마다)          : SpawnRate, SpawnBurst, 루프·지속 시간
     ├─ Particle Spawn (태어날 때 1번)       : Lifetime, Position(점·구·원뿔·메시 표면), Velocity, Size, Color, Rotation
     ├─ Particle Update (프레임마다)         : Gravity, Force, Drag, CurlNoise, ColorOverLife, SizeOverLife,
     │                                         Collision(평면·깊이 버퍼·물리), KillVolume, Attractor
     ├─ Event Handlers                        : OnDeath / OnCollision → 다른 에미터에서 생성 (서브 에미터)
     └─ Renderers                             : Sprite(빌보드·속도 방향·고정 축), Mesh, Ribbon(트레일), Light
```

- **모듈 = 작은 함수 하나**(입력 값 몇 개 → 파티클 속성 변경). 내장 모듈은 C++(CPU) + GLSL(GPU) 두 구현을 같은 이름·같은 입력으로 둡니다. 순서는 스택 순서 그대로.
- **값 종류**(Niagara의 dynamic input과 같음): 상수, 범위 랜덤(min..max), **커브**(수명 0..1에 따른 값), **그라디언트**(색), 시스템 파라미터 참조(`@Intensity`), 간단한 식(`@Radius * 2`, E-4의 `Core/Expr` 확장).
- **파티클 속성**은 고정 세트(위치·속도·색·크기·회전·수명·나이·시드) + 모듈이 필요할 때 추가(`Mass`, `Custom1`). 메모리는 속성별 배열(SoA) — CPU는 SIMD, GPU는 구조화 버퍼에 그대로.

## 파일 형식 (.vfx, JSONL — 장면과 같은 규칙)

```jsonl
{"vfx":"Explosion","params":{"Color":[1,0.6,0.2,1],"Intensity":1}}
{"emitter":"Fire","sim":"cpu","max":200,"space":"world"}
{"stage":"emitter-update","module":"SpawnBurst","count":80}
{"stage":"particle-spawn","module":"Lifetime","value":[0.4,0.9]}
{"stage":"particle-spawn","module":"VelocityCone","angle":35,"speed":[3,7]}
{"stage":"particle-update","module":"Gravity","value":[0,-4,0]}
{"stage":"particle-update","module":"ColorOverLife","gradient":[[0,"@Color"],[0.6,[0.3,0.1,0.05,1]],[1,[0,0,0,0]]]}
{"stage":"render","module":"Sprite","material":"M_Flame","facing":"camera","flipbook":[4,4]}
{"emitter":"Sparks","sim":"gpu","max":2000}
…
```

- 한 줄 = 한 모듈: 순서 바꾸기·끄기(`"enabled":false`)가 한 줄 수정이고 diff가 깔끔.
- `bdg vfx view Explosion`은 스택을 들여쓰기로 보여 줌, `bdg validate`가 모르는 모듈·잘못된 단계·예산 초과를 알려 줌.

## 시뮬레이션 경로

| | CPU | GPU (컴퓨트) |
|---|---|---|
| 개수 | 에미터당 수백~수천 | 수만~수십만 |
| 충돌 | 물리(Jolt) 레이캐스트, 평면 | 깊이 버퍼(화면에 보이는 것), 평면, SDF(나중) |
| 이벤트·서브 에미터 | 지원 | 생성 수 카운터로 제한적 지원 |
| 결정성 | 완전 | 같은 GPU에서만 |
| 플랫폼 | 전부 | 컴퓨트 셰이더가 있는 곳(데스크톱·최근 모바일), 없으면 CPU로 자동 대체 + 경고 |

- 고정 타임스텝(기본 60 Hz, 느려지면 최대 4스텝) + 렌더 보간. 화면 밖·멀리 있으면 업데이트 간격을 늘림(LOD), bounds가 절두체 밖이면 그리기 생략(3-10 컬링 재사용).
- 워밍업(`warmup: 2s`)으로 시작부터 꽉 찬 연기.

## 렌더링

- 알파 블렌드는 에미터 단위 정렬 + (옵션) 파티클 단위 정렬, 가산·곱셈 블렌드, **소프트 파티클**(깊이 사전 패스로 벽과 닿는 곳을 부드럽게 — 3-5b·E-6 재사용), 플립북 아틀라스, 조명 받는 파티클(구형 법선 근사, Forward+ 라이트 목록 재사용), 그림자는 높음 옵션.
- 반 해상도 투명 패스(최고 끔): 연기가 화면을 덮을 때 비용 절반.

## 품질 단계·예산

| 단계 | 최대 파티클(장면 전체) | GPU 경로 | 소프트 파티클 | 조명 |
|---|---|---|---|---|
| 최소 | 500 | 끔(CPU 대체) | 끔 | 끔 |
| 낮음 | 2,000 | 끔 | 끔 | 끔 |
| 보통 | 10,000 | 켬 | 켬 | 정점 |
| 높음 | 100,000 | 켬 | 켬 | 픽셀 |
| 최고 | 500,000 | 켬 | 켬 | 픽셀 + 그림자 |

- 에미터마다 `scalability`: 단계별 개수 배율·끄기. 예산 칩(3-7)에 "파티클 수·시뮬 ms" 막대 추가, 초과하면 무거운 에미터를 골라 줌.

## 에디터

- **VFX 편집기**(에셋을 열면): 왼쪽 모듈 스택(Niagara처럼 단계별 접기, 끌어서 순서 바꾸기, 체크로 끄기, 모듈 추가 검색), 가운데 미리보기 뷰포트(재생·일시정지·한 프레임·처음부터·시간 배율 — 3-6b 도구 재사용), 오른쪽 선택 모듈 인스펙터(E-4 칸 편의 그대로 + **커브·그라디언트 편집기** 새로).
- 장면에서 `ParticleSystem` 컴포넌트를 고르면 씬 뷰에서 바로 재생(플레이 없이), bounds 상자·에미터 이름 표시.
- 통계: 에미터별 살아 있는 개수, CPU/GPU ms, 그리기 수.

## API (모든 언어 같은 이름 — easy-api.md)

- `Vfx.Play("Explosion", pos, {Color = red})` → 핸들, `handle.Stop()`, `handle.Set("Intensity", 2)`.
- `ParticleSystem` 컴포넌트: asset, autoplay, loop, seed, 파라미터 덮어쓰기. Graph 노드는 E-8 리플렉션으로 자동(`ParticleSystem.Play`, `ParticleSystem.SetParameter`).

## 단계 (사용자 검토 후)

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| **P-1** | CPU 시뮬 + Sprite 렌더 + 기본 모듈 12개(Spawn Rate/Burst, Lifetime, Position 점·구·원뿔, Velocity, Size, Color, Gravity, Drag, Color/Size over life) + `.vfx` 형식 + `ParticleSystem` 컴포넌트 + 씬 뷰 재생 | 불꽃·연기·불티 예제 3개가 모든 품질 단계에서 보이고, 같은 시드 = 같은 이미지 |
| **P-2** | VFX 편집기(모듈 스택·미리보기·커브/그라디언트) + `bdg vfx view` + 예산 막대 | 편집기에서 예제를 처음부터 만들 수 있음 |
| **P-3** | GPU 경로(같은 모듈의 컴퓨트 버전), 깊이 충돌, 소프트 파티클, 반 해상도 | 10만 파티클 높음 60 fps(기준 GPU), CPU와 GPU 결과 모양이 같음 |
| **P-4** | Mesh·Ribbon·Light 렌더러, 물리 충돌, 이벤트·서브 에미터, 커얼 노이즈 | 총알 궤적(리본)·파편(메시)·폭발 섬광(라이트) 예제 |
| **P-5** | Graph로 커스텀 모듈(Niagara Scratch Pad처럼), 시스템 파라미터 Graph 연결 | 사용자 모듈 하나가 CPU·GPU 양쪽에서 동작 |

## 구현 현황 — P-1 (2026-11-25)

코드: `Engine/VFX/` — `VfxAsset.*`(`.vfx` 읽기), `VfxWorld.*`(CPU 시뮬), `VfxRender.*`(빌보드 그리기), `VfxComponents.h`(`ParticleSystem`). 렌더러에는 훅 하나(`RenderExtras::transparent`: 장면 패스의 HDR 타깃 안, 깊이 검사·쓰기 없음, 블룸·톤 매핑 전). 플레이 모드가 시뮬을 돌리므로 에디터 Scene·Game 뷰와 빌드한 게임에서 똑같이 보입니다.

- **`.vfx`** = 위 형식 그대로(한 줄 = 모듈, 순서 = 스택, `"enabled":false`로 끄기). 에미터 줄: `max`, `duration`, `delay`, `loop`, `space`(`world`/`local`). 숫자는 `[min, max]` 범위 가능(시드 생성기). 모르는 모듈·틀린 단계·`material`·`flipbook`·`"sim":"gpu"`는 경고로 알려 주고 나머지는 읽음.
- **모듈 16개**: emitter-update `SpawnRate`(`rate`/초)·`SpawnBurst`(`count`, `time`; 루프마다 다시); particle-spawn `Lifetime`·`PositionPoint`·`PositionSphere`(`radius`, `surface`)·`PositionCone`(`angle`, `length`, `axis`)·`Velocity`(`value`, `random` ±)·`VelocityCone`(`angle`, `speed`, `axis`)·`Size`·`Color`; particle-update `Gravity`·`Drag`·`ColorOverLife`(`gradient`, 곱)·`SizeOverLife`(`curve`, 곱)·`Collision`(땅 평면 `plane` 높이, `bounce`, `friction`, `kill`); render `Sprite`(`blend` alpha/additive, `intensity` — 1보다 크면 블룸으로 빛남).
- **시뮬**: 고정 60 Hz 스텝(한 프레임 최대 4스텝, 더 느리면 시간을 버림), 시드가 같으면 같은 결과(단위 테스트가 상태 해시 비교). 효과마다 생성기 하나, `ParticleSystem.seed` 0이면 오브젝트 id에서.
- **품질 단계 예산**: 장면 전체 살아 있는 파티클 상한 최소 500 · 낮음 2,000 · 보통 10,000 · 높음 100,000 · 최고 500,000(렌더러가 보는 단계). 넘는 생성은 버리고 센다(`dropped`). 에미터 `max`도 따로 지킴.
- **그리기**: 카메라를 보는 부드러운 원형 스프라이트(CPU에서 사각형을 만들어 한 번에), 알파는 뒤→앞 정렬, 가산은 정렬 없음.
- **`ParticleSystem` 컴포넌트**: `effect`(이름 또는 경로), `playOnStart`, `loop`(Effect/Loop/Once), `seed`, `particles`(읽기 전용, 지금 살아 있는 수), 함수 `Play()`·`Stop()`(C#에서 `Get<ParticleSystem>().Play()`). 오브젝트를 따라 움직이고, 오브젝트가 지워지면 새로 안 뿜고 남은 것이 끝나면 사라짐.
- **C#**: `Vfx.Play("Spark", 위치)` → `Effect`(`Stop`, `Playing`, `Particles`), Behaviour의 `PlayEffect("Spark")`([easy-api 6-5b](easy-api.md#c-구현-현황--세이브이벤트레이캐스트이펙트-6-5b-2026-11-25)).
- **FPS 템플릿**: 표적에 맞으면 `Assets/Effects/Spark.vfx`(불꽃 18개, 중력·땅 튕김·색 변화·가산 6배).

검사: 단위 테스트(읽기·문제 목록, 버스트·비율로 개수, 수명·죽음, 중력·땅 튕김, 같은 시드 = 같은 상태, 단계별 상한·에미터 `max`, 컴포넌트 재생·따라가기·Play/Stop·지운 오브젝트), `BDG_VFX_TEST`(에디터: 카메라 앞 불길 — 살아 있는 수 = 비율×시뮬 시간, 정상 상태 = 비율×수명, 죽는 파티클, 컴포넌트 표시, Game 뷰 밝기가 파티클을 지웠을 때보다 높음, 3000개 버스트가 최소에서 500으로 잘리고 최고에서는 그대로, 정지하면 비움) → `vfx test: count=1 render=1 tiers=1 cleared=1`, `BDG_GAMEAPI_TEST`의 `vfx=1`, FPS 템플릿 `sparks=1`(CI).

**P-1에서 남은 것(다음 단계로)**: 플레이하지 않을 때 씬 뷰 미리보기와 bounds 상자, 시스템 파라미터(`@Color`)·식, 재질·플립북 아틀라스, 소프트 파티클·조명 받는 파티클·반 해상도, 물리(Jolt) 충돌(지금은 땅 평면), 워밍업, 화면 밖 LOD·컬링, 예산 칩의 파티클 막대, 속성별 배열(SoA)·SIMD, 렌더 보간. **P-2**(편집기: 모듈 스택 UI·미리보기·커브/그라디언트 편집기, `bdg vfx view`)와 **P-3**(GPU 경로) 이후는 위 표대로.

## 구현 현황 — P-2 편집기 (2026-12-24)

- **VFX 탭**(씬 뷰 옆): 에셋 메뉴·명령 팔레트의 "새 VFX 이펙트", 창 › VFX, Project에서 `.vfx` 고르기로 열립니다. 왼쪽 모듈 스택(에미터 → 4단계, 모듈마다 켜기 상자, 끌어서 같은 단계 안에서 순서 바꾸기, 단계별 "+", 우클릭 메뉴, Delete), 가운데 미리보기(재생·정지 Space / 한 프레임 → / 처음부터 R / 시간 배율, 끌어서 돌리기·휠 확대, **예산 막대**: 살아 있는 수 / 품질 단계 상한·시뮬 ms·버린 수), 오른쪽 상세(에미터·모듈 값, **수명 커브**와 **색 그라디언트** 편집: 빈 곳 클릭 = 키 추가, 끌기, 우클릭 삭제).
- 편집은 `.vfx` 텍스트를 `animasset` 명령 하나로 다시 씁니다(Ctrl+Z / Ctrl+Y). 손대지 않은 줄은 그대로, 모르는 모듈·주석도 남습니다. 꺼 둔 모듈(`"enabled":false`)은 파일에 남고 실행만 안 합니다.
- `bdg vfx view <이름|파일>`: 스택을 단계별로 들여써서 보여 줍니다.
- 미리보기는 플레이 없이 돌아가며, 물리 충돌은 없고 땅 평면만 씁니다. 씬에 놓은 컴포넌트를 플레이 없이 씬 뷰에서 재생하는 것과 bounds 상자는 아직 없습니다.

## 구현 현황 — P-3 GPU 경로 (2026-12-24)

- 에미터 `"sim":"gpu"`(편집기의 GPU 칸): 태어날 때 모듈은 CPU 경로 코드를 그대로 쓰고(같은 시드 = 같은 시작값), 새 파티클만 저장 버퍼에 올려 **컴퓨트 셰이더**가 갱신(수명·중력·저항·땅 평면·깊이 충돌)합니다. 버텍스 셰이더가 버퍼를 바로 읽어 그립니다. CPU는 버퍼를 되읽지 않고 수명으로 슬롯과 살아 있는 수를 압니다. 코드: `Engine/VFX/VfxGpu.h`, `VfxRender.cpp`.
- **깊이 충돌**(`Collision`의 `"depth":true`)과 **소프트 파티클**(`Sprite`의 `"soft":미터`, CPU·GPU 모두): 렌더러의 깊이 사전 패스를 씁니다(`RenderExtras::needDepth`, `Renderer3D::SceneGeometry()`). 깊이 충돌은 화면에 보이는 것에만, 월드 공간 에미터만.
- **대체**: 컴퓨트 셰이더가 안 만들어지거나 `BDG_VFX_GPU=0`, 또는 품질 단계가 보통 아래이면 CPU로 돌고 모양이 같습니다(개수는 단계 상한).
- **측정**(이 PC, RTX 5070 Ti Laptop, 1280×720): 98,987개에서 시뮬 1스텝 + 렌더 **0.62 ms/프레임**. 같은 효과의 CPU·GPU 그림 차이는 8×8 블록 밝기로 0.00.
- **남은 것**: GPU 알파 블렌드는 정렬하지 않음(가산은 상관없음), 반 해상도 투명 패스, 조명 받는 파티클, GPU 에미터의 이벤트(P-4는 CPU 에미터).

## 구현 현황 — P-4 렌더러·이벤트·컬 노이즈 (2026-12-24)

| 모듈 | 값 | 동작 |
|---|---|---|
| `CurlNoise` (갱신) | `value` 세기(m/s²), `frequency`, `scroll` | 발산 없는 소용돌이 흐름 |
| `Mesh` (렌더) | `shape` cube·sphere·cone, `spin` | 파티클 색·크기의 **진짜 장면 물체**(조명·그림자). 화면당 500개 |
| `Ribbon` (렌더) | `blend`, `intensity`, `length`(초) | 지나온 길을 따라 카메라를 보는 띠, 꼬리로 옅어짐. 점 16개 |
| `Light` (렌더) | `radius`, `intensity` | 파티클 색의 점 조명. 에미터당 8개, 화면당 32개 |

- **서브 에미터**: 에미터 줄의 `"from":"이름","on":"death"|"collision","inherit":0..1`. 그 에미터 파티클이 죽거나 땅에 부딪힌 자리에서 `SpawnBurst` 개수만큼 태어납니다(자기 시계는 없음). `Stop`하면 더 터지지 않습니다.
- 이 기능을 쓰는 에미터는 CPU에서 돕니다(`"sim":"gpu"`는 무시). 충돌 이벤트는 땅 평면만.
- **예제**: `Templates/fps/Assets/Effects/`의 `BulletTrail.vfx`(꼬리·연기·빛), `Debris.vfx`(육면체 파편 + 부딪힌 자리 먼지), `Explosion.vfx`(섬광 빛·불똥 꼬리·연기). 검사 `BDG_VFX_P4_TEST`(`BDG_VFX_P4_PNG=<폴더>`로 그림 저장).
- **남은 것**: 임의 메시 파일, 빌보드 정렬(늘이기·속도 정렬), 메시 인스턴싱(지금은 개당 드로우 콜), P-5(머티리얼 그래프 파티클).

## 결정이 필요한 것 (사용자)

1. **편집 방식**: 위 **모듈 스택**(Niagara·Shuriken식, 추천 — 배우기 쉽고 AI가 텍스트로 고치기 쉬움)으로 먼저 가고 노드 그래프는 P-5의 커스텀 모듈에서만 쓸지, 처음부터 Unity VFX Graph처럼 노드 그래프로 갈지.
2. **GPU 경로 시기**: P-3(편집기 다음, 추천)로 둘지, 대량 파티클이 급하면 P-1 직후로 당길지.
3. **첫 예제 세트**: 불꽃·연기·불티(추천) 외에 꼭 먼저 필요한 이펙트(비·눈, 총구 화염, 마법 등)가 있는지.

## 구현 현황 — P-5 커스텀 모듈 (2026-12-24)

`particle-update`의 `Custom` 모듈은 작은 노드 그래프입니다. 노드·검사·노드별 오류는 머티리얼 그래프의 것(`CompileMatBody`)을 그대로 씁니다.

```json
{"stage":"particle-update","module":"Custom","nodes":[{"id":"up","node":"Multiply","in":{"a":[0,6,0],"b":"dt"}},{"id":"v","node":"Add","in":{"a":"velocity","b":"up"}}],"out":{"Velocity":"v"}}
```

- **입력**: `age` `life` `age01` `seed`(파티클마다 고정, 0~1) `time`(시작부터 초) `dt` `position` `velocity` `color` `size`
- **출력**: `Position` `Velocity` `Color` `Size`. 값을 **바꿔 놓습니다**(`Color`에 `color * 0.9`를 연결하면 매 스텝 누적). ColorOverLife·SizeOverLife는 그 뒤에 곱해집니다.
- **노드**: Constant Add Subtract Multiply Divide Lerp Clamp Saturate Power OneMinus Abs Sin Cos Min Max Floor Fract Smoothstep Dot Normalize Time. 텍스처·화면·노이즈 노드는 CPU에서 같은 값을 낼 수 없어 뺐습니다.
- **양쪽 경로**: CPU는 노드별 계산(`VfxGraph.cpp`), GPU는 그 에미터용 갱신 셰이더를 만듭니다(에미터당 8개까지).
- **오류**: 해당 노드 id와 함께 보고하고 그 모듈만 건너뜁니다. 나머지 효과는 그대로 돕니다. VFX 편집기의 모듈 요약과 "상세"에도 표시됩니다.
- **확인**: 단위 테스트, `BDG_VFX_GPU_TEST custom=1`(CPU·GPU 그림 비교).
- **편집 화면**: VFX 탭에서 Custom 모듈을 고르고 **그래프 편집**. `.material`과 같은 그래프 화면에서 노드를 잇습니다(고를 수 있는 노드는 위 목록뿐). 컴파일되는 편집은 바로 `.vfx`에 저장되고 왼쪽 아래 **이펙트 미리보기**가 따라옵니다. 오류는 그 노드에 빨갛게 표시되며 파일은 마지막으로 되던 그래프를 유지합니다. 되돌리기 가능. 검사 `BDG_VFXGRAPH_TEST`.
- **시스템 파라미터**: `"vfx"` 줄의 `"params":{"rate":60,"tint":[1,0,0,1]}`(이름은 영문·숫자·`_`, 값은 숫자 1~4개, 최대 8개). 모듈에서는 `"@rate"`로 씁니다(SpawnRate·SpawnBurst·Lifetime·Velocity·Color·Size·Gravity). Custom 모듈에서는 이름이 그대로 입력입니다(`"b":"lift"`). 실행 중 효과 하나의 값 바꾸기: C# `smoke.Set("rate", 80)`, `Vfx.Set(오브젝트, "tint", 색)`, Graph 노드 `Vfx.Play`(이펙트 재생) → `Vfx.Set`(이펙트 값 바꾸기). 색 3개 값은 알파 1. CPU·GPU 에미터 모두 반영됩니다. 편집기에서 파라미터를 추가하는 화면은 없습니다(`.vfx`에서 적음). Lua도 같은 이름입니다(`Vfx.Play`, `효과:Set`, `Vfx.Set(오브젝트, …)`). C++ 모듈에는 아직 `vfx.*` 함수가 없습니다.
- **남은 것**: 0 벡터의 `Normalize`는 GPU에서 정의되지 않음(CPU는 0).

