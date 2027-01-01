# 머티리얼과 텍스처 (언리얼식)

작성 2026-11-22. 사용 방식은 언리얼의 **머티리얼 → 머티리얼 인스턴스** 구조를 따르고, 언리얼의 불편한 점(셰이더 컴파일 대기, 순열 폭발, 바이너리 에셋)은 고칩니다.

## 1. 구조

```
Master Material (.material)          노드 그래프로 셰이더를 만듦 (아티스트·테크니컬 아티스트)
   └─ Material Instance (.matinst)   파라미터 값만 바꿈, 컴파일 없음 (대부분의 사용자)
        └─ Material Instance         인스턴스의 인스턴스도 가능 (상속)
Dynamic Instance (실행 중)           스크립트에서 값 변경: SetFloat("Wetness", 0.7)
```

| 언리얼 | 비둘기 엔진 |
|---|---|
| Material / Material Instance Constant / MID | `.material` / `.matinst` / 실행 중 인스턴스 |
| Material Editor (노드) | **그래프 에디터 공통 화면** (Graph·애니메이션 그래프와 같은 조작) |
| Material Function | 머티리얼 함수 (`.matfunc`), 패키지로 공유 |
| Material Parameter Collection | 전역 파라미터 묶음 (날씨, 시간대 등) |
| Static Switch | **최소화** (아래 "순열 관리") |

## 2. 머티리얼 그래프

- **출력 노드:** Base Color, Metallic, Roughness, Normal, Emissive, Opacity, AO, World Offset(정점 이동), Subsurface.
- **셰이딩 모델:** Default Lit(PBR), Unlit, Subsurface, Clear Coat, Two-Sided Foliage, Hair·Cloth는 이후.
- **블렌드 모드:** Opaque, Masked, Translucent, Additive.
- **노드 종류:** 텍스처 샘플, 수학, UV(패닝·회전·트리플래너), 시간, 정점 색, 월드 좌표, 프레넬, 노멀 합성, 파라미터(Scalar·Vector·Texture·Switch), 커스텀 HLSL/GLSL 노드.
- **실시간 미리보기:** 구·큐브·평면·씬 안 오브젝트에서 바로 확인. 노드마다 작은 미리보기 썸네일.
- **식 노드:** Graph처럼 짧은 식을 노드 하나에 쓸 수 있음 (`"in":{"uv":"uv * tiling + time * pan"}`).

### 텍스트 저장 (AI가 읽고 고침)
```jsonl
{"material":"M_Rock","domain":"surface","shading":"lit","blend":"opaque","defaults":"1.0"}
{"param":"BaseTint","type":"color","value":"#b8b2a6","group":"Color"}
{"param":"Roughness","type":"float","value":0.8,"range":[0,1],"group":"Surface"}
{"param":"Albedo","type":"texture","value":"guid:7f3a…","group":"Textures"}
{"id":"t1","node":"TextureSample","in":{"tex":"Albedo","uv":"uv * 2"}}
{"id":"c1","node":"Multiply","in":{"a":"t1.rgb","b":"BaseTint"}}
{"out":"BaseColor","from":"c1"}
{"out":"Roughness","from":"Roughness"}
```
```jsonl
{"instance":"MI_Rock_Wet","parent":"M_Rock"}
{"set":"Roughness","value":0.25}
{"set":"BaseTint","value":"#8d8a84"}
```

### 구현 현황 — 머티리얼 그래프 (5-2b, 2026-12, 첫 부분: 컴파일러)

- **셰이더 훅**: 장면 프래그먼트 셰이더의 `main()`은 표면을 `Surface EvalSurface()` 하나로만 얻습니다(기본 색·불투명도, 금속성, 거칠기, 발광, 탄젠트 공간 법선, 가림). 조명·그림자·GI·반사·안개·디버그 뷰는 `main()`에 그대로 있고 이 구조체만 읽습니다. `Renderer3D::FragmentSource(surfaceFn)`이 다른 표면 함수로 셰이더 전체를 만들고, `DefaultSurfaceFn()`이 기본(PBR 파라미터 × 맵)입니다. 기본 장면의 그림은 같습니다.
- **그래프 → GLSL** (`Render3D/MaterialGraph.*`): `.material`의 `{"id","node","in"}`·`{"out","from"}` 줄과 `{"param"}` 줄을 읽어 `EvalSurface()`로 컴파일합니다. 노드 31개: 상수, UV(TexCoord · Tiling · Panner · Rotator), TextureSample · NormalMap, 수학 17개(Add … Smoothstep · Dot · Normalize), Time, Fresnel, Noise, VertexColor(지금 메시에 정점 색이 없어 흰색), WorldPosition. 입력은 노드 id, `id.rgb` 같은 성분, 파라미터 이름, `uv`·`time`, 숫자, `#rrggbb`, `[r,g,b]`. 출력은 BaseColor · Metallic · Roughness · Normal · Emissive · Opacity · AO, 그리고 아래 재질 종류의 아홉 값(연결한 것만 셰이더에 쓰이므로 다른 그래프의 셰이더와 해시는 그대로입니다).
- **캐시 키**: 같은 그래프 = 같은 GLSL = 같은 해시(`MatCompiled.hash`). 파라미터 값은 코드에 들어가지 않고 재질별 블록(`uMatP`, 칸마다 vec4, 0번 칸 = 시간)에서 읽으므로 인스턴스는 새 셰이더가 아닙니다. 텍스처 파라미터는 `uMatTex<N>`(바인딩 12부터).
- **오류**: 노드에 붙습니다(`MatCompileError.node`: 모르는 노드 · 없는 입력 · 순환 · 모르는 이름 · 같은 id · 텍스처 자리에 값…). 실패하면 `surfaceFn`이 비어 있어 호출하는 쪽이 마지막으로 잘 된 셰이더를 그대로 씁니다(물체가 안 보이게 되지 않음). `Renderer3D::CompileSurface`로 GPU 드라이버가 받는지도 확인합니다.
- 시험: 단위 테스트 3개(`Tests/MaterialGraphTests.cpp`: 예제 · 같은 그래프 같은 셰이더 · 라이브러리 모든 노드 · 오류 위치), `BDG_MATGRAPH_TEST`(CI game 그룹: 모든 노드와 예제가 **GPU에서 컴파일**, 깨진 표면은 거부).
- **렌더러 (5-2b 둘째 부분)**: `Material3D.graph`가 있으면 렌더러가 그래프 해시마다 파이프라인(불투명 · 양면 · 블렌드, 알파 마스크용 그림자 · SSAO 프리패스)을 한 프레임에 한 해시씩 만듭니다. 만드는 동안(그리고 드라이버가 거부하면 계속) 그 물체는 표준 표면으로 그려집니다 — GL은 스레드에서 컴파일할 수 없어 **프레임에 나눠서** 만드는 방식입니다. 파라미터는 물체마다 `lightmap.z`가 가리키는 재질 블록(저장 버퍼 12번)에서 읽고(0번 칸 = 시간), 텍스처 파라미터는 텍스처 유닛 12부터 묶입니다. `.material`의 `node`/`out` 줄은 `MaterialDef.graphLines`로 읽고 저장하며 인스턴스(`.matinst`)는 부모의 그래프를 물려받습니다. 컴파일 오류는 노드 이름과 함께 로그에 남고(`MaterialLibrary::GraphErrors`), 마지막으로 컴파일된 그래프가 있으면 그것이 계속 쓰입니다. 알파 마스크 머티리얼의 그림자·SSAO 프리패스는 그래프의 Opacity를 씁니다.
- **같은 그림, 비용** (`BDG_MATRENDER_TEST`, CI game 그룹): 표준 파라미터를 그대로 그래프로 쓴 구와 표준 구의 Scene 뷰가 **픽셀 단위로 같음**(다른 픽셀 0). 구 50개에 재질 50개(그래프 5종 × 자기 파라미터): 프레임 평균 표준 1.85~1.97 ms, 그래프 1.51~1.66 ms (이 PC, 소프트웨어가 아닌 GPU; 차이 없음).
- **편집기 화면 (5-2b 셋째 부분)**: `.material`을 Graph 탭에서 엽니다(툴바의 파일 메뉴에 `.material`도 나옴). 스크립트 그래프와 **같은 캔버스·선·되돌리기·노드 목록·선을 빈 곳에 놓으면 맞는 노드만 찾기·작은 지도**를 씁니다. 파일의 노드는 `Mat.<노드>` 노드, `{"out"}` 줄은 노드 하나("머티리얼 출력")의 입력이 되고, 그 밖의 줄(`{"material"}` 머리, `{"param"}`, 주석)은 **그대로** 보관했다가 저장할 때 맨 앞에 다시 씁니다(`Render3D/MaterialGraphDoc.*`). 위치는 노드 줄의 `"pos":[x,y]`로 남습니다. 편집 때마다 렌더러와 같은 컴파일러로 검사해 **오류를 그 노드에 빨갛게** 띄우고, 파일은 그대로 저장됩니다(렌더러는 마지막으로 잘 된 셰이더를 씀). GraphEditor가 필요로 한 작은 연결은 `GraphDoc.material`, `GraphEditor::Catalog`(재질 문서면 재질 노드), `PinType`(숫자 · 벡터 · 텍스처)입니다. 숫자와 벡터는 서로 이을 수 있습니다(컴파일러가 바꿈).
- 시험: `Tests/MaterialGraphDocTests.cpp`(파일 ↔ 그래프 왕복에서 같은 셰이더, 나머지 줄 그대로, 오류 위치), `BDG_MATEDIT_TEST`(CI game 그룹, 두 배율: 열기 · 빨간 노드 없음 · 링크 목록이 출력에 이을 노드를 내고 이어짐 · 저장 · 되돌리기 한 번 · 오류가 노드에).
- **미리보기와 파라미터 (5-2b 넷째 부분)**: 그래프 캔버스 왼쪽 아래 작은 패널에 **구 / 큐브**로 머티리얼을 보여 주고, 끌어서 돌리고 휠로 확대합니다(`GraphEditorPreview.cpp`, 그림은 `AssetPreviews::Live`가 프레임의 2D 그리기 전에 그림). 컴파일 오류가 없는 편집은 **파일에 바로 저장**돼 미리보기·Details·장면의 머티리얼이 함께 바뀝니다(오류가 있으면 저장하지 않고 마지막으로 잘 된 셰이더가 남음). 그래프가 열려 있으면 Details가 그 머티리얼을 보여 주고, **파라미터**(이름 · 값; 실수 · 색 `#rrggbb` · 텍스처 경로)를 거기서 고치면 파일에 쓰입니다. 머티리얼 인스턴스(`.matinst`)는 부모의 파라미터를 보여 주고 **바꾼 것만** 자기 파일에 씁니다. 그래프와 Details가 같은 파일을 만지므로 그래프는 저장 때마다 머리글·파라미터 줄을 파일에서 다시 읽습니다. 출력 노드 등은 가장 긴 핀 이름에 맞춰 넓어집니다.
- **마무리 (5-2b 다섯째 부분)**: 노드 하나를 고르면 **Details에 그 노드의 입력**(핀 이름과 값)이 파라미터 위에 나오고, 거기서 고친 값은 그래프 명령으로 노드에 들어갑니다(되돌리기 가능). 미리보기의 셋째 버튼 "선택"은 장면에서 고른 물체의 `MeshRenderer.mesh`(Cube · Sphere · Plane · Cylinder)에 머티리얼을 씌웁니다. **입력에 식**을 쓸 수 있습니다: `uv * 2`, `saturate((1 - a.r) * 2 + 0.1)`, `lerp([1,0,0], #00ff00, f * 0.5)` — `+ - * /`, 괄호, 단항 `-`, 함수 `sin cos abs floor fract saturate min max pow lerp clamp smoothstep normalize dot`. 식은 컴파일 전에 **Add·Multiply 같은 노드로 풀어서**(`Expander`, MaterialGraph.cpp) 모든 대상(표면 셰이더, 다른 레인의 본문·CPU 단계)이 새 경우 없이 같은 코드를 받고, 식의 오류는 그 식을 가진 노드에 표시됩니다(스크립트 그래프의 식 파서는 값 종류(벡터 너비)가 달라 쓰지 않았습니다).
- **빼놓은 것**: 선택한 메시가 모델 에셋이면 구로 대신 보여 줍니다, 파라미터의 범위(`range`)와 Bool 표시, 노드 썸네일, 셰이더 캐시·순열 수 표시(파이프라인은 해시마다 하나라 같은 그래프는 한 번만 컴파일됨), 디스크에 저장하지 않은 채 미리보기만 하기(지금은 오류 없는 편집이 곧바로 파일에 저장됨).

### 재질 종류 (GFX-3)

`.material` / `.matinst`의 파라미터(또는 그래프 출력)로 켭니다. 값이 0이면 꺼지고, 넷 다 0인 재질은 예전과 같은 그림입니다.

| 파라미터 | 뜻 |
|---|---|
| `ClearCoat`(0~1), `ClearCoatRoughness` | 표면 위의 투명한 막: 자동차 도장, 옻칠. 노멀 맵이 아니라 메시의 노멀로 비춥니다 |
| `Subsurface`(0~1), `SubsurfaceColor` | 피부: 빛이 명암 경계를 넘어 돌아가고, 지정한 색이 가장 멀리 갑니다 (두께를 재는 산란은 아닙니다) |
| `Sheen`(0~1), `SheenColor`, `SheenRoughness`(0.4~1) | 천: 섬유가 만드는 가장자리 광택 (Charlie 분포) |
| `Anisotropy`(-1~1), `AnisotropyAngle`(도) | 머리카락, 결 있는 금속: 접선 방향으로 늘어난 하이라이트와 반사 |

Medium 이상의 픽셀 조명에서만 보입니다 (Low의 정점 조명과 Potato는 표준 재질 그대로). 확인: `BDG_MATKIND_TEST=1` (흰 방 에너지 검사 포함, `BDG_MATKIND_PNG=<폴더>`로 켠/끈 그림).

### 정점 움직임 — World Offset (MAT-1, 2027-01-01, 1단계)

머티리얼 그래프의 출력에 **WorldOffset**(vec3, 미터)과 **MaxOffset**(숫자, 미터)이 생겼습니다. 바람에 흔들리는 풀, 물결 같은 움직임을 정점마다 더합니다. 언리얼의 World Position Offset과 같은 자리입니다.

```jsonc
{"id":"tm","node":"Time"}
{"id":"sw","node":"Sin","in":{"x":"tm"}}
{"id":"w1","node":"Multiply","in":{"a":[1,0,0],"b":"sw"}}
{"out":"WorldOffset","from":"w1"}     // 월드 좌표에 더해지는 이동(미터)
{"out":"MaxOffset","from":0.5}        // 가장 멀리 움직이는 거리. 물체 경계가 이만큼 커진다
```

- **어디서 움직이나**: 장면(`kVS`), SSAO 깊이 프리패스(같은 `kVS`), 그림자(`kShadowGraphVS`)가 같은 `EvalWorldOffset()`을 부릅니다. 그래서 물체와 그림자와 깊이가 같이 움직입니다. 오프셋이 있는 머티리얼은 알파 마스크가 아니어도 그래프용 그림자·프리패스 파이프라인을 씁니다.
- **쓸 수 있는 노드**: 픽셀이 필요 없는 것만(상수·사칙·Sin/Cos·Lerp·Clamp·Smoothstep·Noise·Time·Panner·Rotator·TexCoord·WorldPosition 등). TextureSample, NormalMap, Fresnel, VertexColor는 **그 노드에** "정점 움직임: 여기서는 쓸 수 없는 노드" 오류가 납니다. (정점에서 텍스처 읽기는 MAT-1 다음 단계.)
- **MaxOffset**: 없으면 경고(`material: ... WorldOffset이 있는데 MaxOffset이 없습니다`)가 뜨고 경계가 안 커집니다. 멀리 보이는 가장자리에서 풀이 잘리거나 그림자가 사라질 수 있습니다. 숫자가 아니면 오류.
- **기존 머티리얼은 그대로**: 정점 출력이 없으면 표면 GLSL·해시·정점 셰이더 글자까지 이전과 같고, 비용도 같습니다(단위 테스트가 확인).
- **아직 안 된 것(다음 단계)**: 모션 벡터(TAA 잔상), GPU 컬링·GPU 그림자 컬링(오프셋 물체가 있으면 CPU 경로), 웹 GLES 확인. **광선 추적(반사·그림자)은 오프셋을 무시합니다**(정적 구조를 씀). 파이프라인이 실패하면 마지막 정상본을 유지하는 동작은 MAT-2 단계에서.
- **검사**: 단위 테스트 `material graph: WorldOffset becomes a vertex function ...`, 에디터 검사 `BDG_MATOFFSET_TEST`(드라이버가 장면·그림자 정점 셰이더를 컴파일, 경고 없음), 그림 비교: 오프셋 2m를 준 상자와 오프셋 없이 2m 옆에 둔 상자의 화면(상자와 그림자)이 화소 단위로 같음(`BDG_MATOFFSET_REF=1`).

## 3. 언리얼의 문제를 고치는 부분

| 언리얼에서 불편한 점 | 비둘기 엔진 |
|---|---|
| **셰이더 컴파일 대기** (수천 개, 에디터 시작이 느림) | 머티리얼 인스턴스는 컴파일 없음. 마스터 머티리얼만 컴파일하고, 결과는 해시로 캐시(`.cache/shaders/`) + 팀 공유 캐시. 백그라운드 컴파일 중에는 기본 셰이더로 표시 |
| **순열 폭발** (Static Switch × 품질 × 플랫폼) | Static Switch는 머티리얼당 최대 개수 제한 + 순열 수를 에디터에 표시(`이 머티리얼: 순열 12개`). 가능한 것은 동적 분기·uniform으로 |
| 바이너리 `.uasset`이라 diff·병합 불가 | JSONL 텍스트. git diff로 "Roughness 0.8 → 0.6"이 보임 |
| 낮음 대응이 수동 | 품질 단계별 자동 단순화: 최소는 Unlit 대체, 낮음은 노멀·AO 생략 등 (노드에 `"minTier"` 표시 가능) |
| 원인을 찾기 어려운 성능 문제 | `bdg mat stats M_Rock` → 명령어 수, 텍스처 샘플 수, 순열 수, 단계별 비용을 텍스트로 |

## 4. 텍스처 (언리얼식 임포트 설정)

텍스처를 넣으면 **용도별 프리셋**을 자동으로 고르고, `.meta`에 텍스트로 저장합니다.

| 프리셋 (언리얼 Compression Settings) | sRGB | 압축 (PC / 모바일 / 웹) |
|---|---|---|
| Default (색) | 켬 | BC7 / ASTC 6x6 / KTX2 |
| Normal Map | 끔 | BC5 / ASTC 5x5 / KTX2 |
| Masks (R=AO, G=Roughness, B=Metallic 패킹) | 끔 | BC7 / ASTC 6x6 / KTX2 |
| Grayscale | 끔 | BC4 / ASTC 8x8 / KTX2 |
| HDR (하늘·라이트맵) | — | BC6H / ASTC HDR / KTX2 |
| UI | 켬 | 무압축 또는 BC7, 밉맵 없음 |

- **이름으로 자동 판별:** `_N`, `_Normal` → Normal Map, `_ORM`/`_MRA` → Masks, `_D`, `_BaseColor` → Default.
- **텍스처 그룹 (언리얼 LOD Group):** World, Character, UI, Effects… 그룹별 최대 해상도를 **품질 단계마다** 지정(예: 낮음에서 World 최대 1024).
- **밉맵, 필터, 래핑, 최대 크기, 스트리밍 여부**를 `.meta`에서 설정.
- **텍스처 에디터:** 채널별 보기(R/G/B/A), 밉 단계 보기, 압축 전후 비교, 메모리 표시.
- **텍스처 스트리밍** (대형 게임 트랙): 화면에 필요한 밉만 올림.
- **가상 텍스처**는 오픈월드용으로 L 트랙에서.

```json
{"guid":"7f3a…","importer":"texture","preset":"normal","group":"world","srgb":false,
 "maxSize":{"potato":256,"low":512,"medium":1024,"high":2048,"ultra":4096},"mips":true,"wrap":"repeat",
 "source":{"file":"Rock_N.png","license":"CC0","author":"…"}}
```

## 5. 스크립트에서

```csharp
var mat = GetComponent<MeshRenderer>().material;   // 처음 접근 시 실행 중 인스턴스 생성
mat.SetFloat("Wetness", 0.7f);
mat.SetColor("BaseTint", Color.red);
Material.SetGlobal("RainAmount", 1.0f);             // 파라미터 묶음(전역)
```
C++ `SetScalarParameter`, Lua `mat:SetFloat`, Graph `Set Material Float` 노드도 같은 이름을 씁니다.

## 6. 일정

| 시기 | 내용 |
|---|---|
| M3 | PBR 기본 셰이더, `.material`(고정 파라미터) + `.matinst`, 텍스처 임포트 프리셋·`.meta`, BC7/BC5 쿠킹 |
| M5 | 머티리얼 그래프 에디터(그래프 에디터 공통), 머티리얼 함수, 노드 미리보기 |
| 1.0 | 품질 단계별 자동 단순화, ASTC·KTX2, 셰이더 캐시 공유, `bdg mat stats` |
| L 트랙 | 텍스처 스트리밍, 가상 텍스처, 지형 레이어 머티리얼 |

## 시차 표면 (GFX-6)

재질에 높이맵을 넣으면 자갈 · 벽돌 같은 요철이 실제로 파여 보입니다. 카메라를 움직이면 시차가 생기고, 해가 낮으면 요철이 스스로 그늘을 만듭니다.

| 값 | 뜻 |
|---|---|
| `HeightMap` | 높이 텍스처의 R 채널. 흰색 = 메시 표면, 검정 = 가장 깊은 곳. 선형(sRGB 아님) 텍스처를 쓰세요 |
| `HeightScale` | 가장 깊은 곳의 깊이(m). 기본 0.05 |

- 노멀맵이 있으면 노멀맵을, 없으면 높이맵에서 만든 노멀을 씁니다.
- 깊이가 화면에서 1~3픽셀보다 작아지는 거리부터 서서히 사라져 노멀맵만 남습니다.
- 품질 Medium 24단계, High 48, Ultra 64(시선이 수직에 가까울수록 1/4까지 줄임), Low 이하는 꺼집니다. `BDG_QUALITY_SET="parallax=0"` 으로 끌 수 있습니다.
- 재질 그래프를 쓰는 재질도 `HeightMap` 을 넣으면 그래프의 텍스처 좌표가 같이 옮겨집니다(그래프 안에 깊이 출력은 없음).

한계: 메시 윤곽과 그림자 맵, 접촉 그림자 · SSAO 는 평평한 메시 기준입니다. 자체 그림자는 해에만 생깁니다. 지형 레이어에는 아직 없습니다.

확인: `BDG_PARALLAX_TEST=1 --frames 12` (CI `project` 그룹), `BDG_PARALLAX_PNG=<폴더>` 로 안뜰 사진을 저장합니다.
