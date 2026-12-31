# 컴포넌트 레퍼런스

장면 파일(`.scene`, 한 줄에 물체 하나)에 쓰는 컴포넌트와 필드입니다. `bdg schema <이름>`과 같은 내용이고,
`bdg set <id> 컴포넌트.필드=값`, `bdg addcomp <id> <컴포넌트>`로 바꿉니다. 이 파일은 `tools/gen_llms.py`가 만듭니다.
이름은 엔진 용어라 영어 그대로 쓰고, 한국어 이름은 에디터 툴팁과 같은 `design-system/project/editor.ko.json`에서 옵니다.

## AIPerception

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `targets` |  | string | `Player` |
| `sightRange` |  | float | `15` |
| `sightAngle` |  | float | `100` |
| `nearRange` |  | float | `2` |
| `eyeHeight` |  | float | `0.7` |
| `targetHeight` |  | float | `0.3` |
| `hearingRange` |  | float | `12` |
| `forgetTime` |  | float | `4` |
| `interval` |  | float | `0.1` |

## Animator (애니메이터)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `graph` | 애니메이션 그래프 | string | — |
| `clip` | 클립 | string | — |
| `speed` | 속도 | float | `1` |
| `crossFade` | 전환 시간 | float | `0.2` |
| `rootMotion` | 루트 모션 | bool | `false` |

## AnimatorIK (애니메이터 IK)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `footIK` | 발 IK | bool | `true` |
| `leftFoot` | 왼발 뼈 | string | `LeftFoot` |
| `rightFoot` | 오른발 뼈 | string | `RightFoot` |
| `maxStep` | 최대 단차 | float | `0.45` |
| `footHeight` | 발 높이 | float | `0` |
| `lookAt` | 바라볼 대상 | string | — |
| `head` | 머리 뼈 | string | `Head` |
| `lookWeight` | 바라보기 비율 | float | `1` |
| `aimSpine` | 척추로 조준 | float | `0.4` |
| `maxLookAngle` | 최대 바라보기 각도 | float | `75` |
| `reachTarget` | 손 뻗을 대상 | string | — |
| `hand` | 손 뼈 | string | `RightHand` |
| `reachWeight` | 손 뻗기 비율 | float | `1` |
| `chainEnd` | 체인 끝 뼈 | string | — |
| `chainLength` | 체인 길이 | int | `3` |
| `chainTarget` | 체인 대상 | string | — |
| `smoothing` | 부드러움 | float | `14` |
| `alignFeet` |  | bool | `true` |
| `maxFootTilt` |  | float | `35` |
| `elbowMin` |  | float | `15` |
| `kneeMin` |  | float | `12` |
| `handIK` |  | bool | `false` |
| `leftHand` |  | string | `LeftHand` |
| `rightHand` |  | string | `RightHand` |
| `leftHandle` |  | string | — |
| `rightHandle` |  | string | — |
| `wallHands` |  | bool | `true` |
| `handReach` |  | float | `0` |
| `handOffset` |  | float | `0.03` |
| `handWeight` |  | float | `1` |

## AudioListener (오디오 리스너(귀))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `volume` | 전체 음량 | float | `1` |

## AudioSource (오디오 소스)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `clip` | 클립 | string | — |
| `group` | 믹서 그룹 | string | `Effects` |
| `volume` | 음량 | float | `1` |
| `pitch` | 음높이 | float | `1` |
| `loop` | 반복 | bool | `false` |
| `playOnStart` | 시작할 때 재생 | bool | `true` |
| `spatial` | 3D 소리 | bool | `true` |
| `minDistance` | 최소 거리 | float | `1` |
| `maxDistance` | 최대 거리 | float | `50` |
| `rolloff` | 거리 감쇠 방식 | AudioRolloff | `Inverse` |
| `rolloffFactor` | 거리 감쇠 배율 | float | `1` |
| `occlusion` |  | bool | `true` |

## AudioZone

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `size` |  | vec3 | `10,4,10` |
| `roomSize` |  | float | `0.5` |
| `wet` |  | float | `0.3` |
| `damping` |  | float | `0.5` |
| `priority` |  | int | `0` |

## BehaviorTree

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `tree` |  | string | — |
| `enabled` |  | bool | `true` |

## Blockout (블록아웃(회색 상자))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `shape` | 모양 | BlockoutShape | `Box` |
| `size` | 크기 | vec3 | `1,1,1` |
| `steps` | 계단 수 | int | `6` |
| `material` | 머티리얼 | string | — |
| `collider` | 충돌체 | bool | `true` |

## Camera (카메라)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `fov` | 시야각 | float | `60` |
| `nearClip` | 가까운 잘림 거리 | float | `0.1` |
| `farClip` | 먼 잘림 거리 | float | `1000` |
| `orthographic` |  | bool | `false` |
| `orthographicSize` |  | float | `5` |

## CameraBookmark (카메라 북마크)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `slot` | 번호 | int | `1` |
| `pivot` | 중심점 | vec3 | `0,0,0` |
| `yaw` | 좌우 각도 | float | `35` |
| `pitch` | 위아래 각도 | float | `-24` |
| `distance` | 거리 | float | `11` |
| `tier` | 품질 단계 | string | — |

## CameraShakeSource (카메라 흔들림 원천)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `shake` | 흔들림 | string | `bdg:Medium` |
| `scale` | 세기 배율 | float | `1` |
| `innerRadius` | 안쪽 반경 | float | `2` |
| `outerRadius` | 바깥 반경 | float | `20` |
| `falloff` | 감쇠 | float | `1` |
| `playOnStart` | 시작할 때 재생 | bool | `false` |

## Collider (충돌체(3D))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `shape` | 모양 | ColliderShape | `Auto` |
| `center` | 중심 | vec3 | `0,0,0` |
| `size` | 크기 | vec3 | `1,1,1` |
| `radius` | 반지름 | float | `0.5` |
| `height` | 높이 | float | `2` |
| `isTrigger` | 트리거 | bool | `false` |

## Collider2D (충돌체(2D))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `shape` | 모양 | Collider2DShape | `Auto` |
| `center` | 중심 | vec2 | `0,0` |
| `size` | 크기 | vec2 | `1,1` |
| `radius` | 반지름 | float | `0.5` |
| `height` | 높이 | float | `2` |
| `isTrigger` | 트리거 | bool | `false` |

## ColorGrading (색 보정)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `lut` | LUT | string | — |
| `intensity` | 강도 | float | `1` |
| `contrast` | 대비 | float | `1` |
| `saturation` | 채도 | float | `1` |
| `temperature` | 색온도 | float | `0` |
| `tint` | 색조 | float | `0` |

## Decal

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `material` |  | string | — |
| `size` |  | vec3 | `1,1,0.5` |
| `color` |  | color | `1,1,1,1` |
| `opacity` |  | float | `1` |
| `order` |  | int | `0` |
| `fadeAngle` |  | float | `75` |
| `normalScale` |  | float | `1` |
| `lifetime` |  | float | `0` |
| `fadeTime` |  | float | `1` |

## GameMode (게임 모드)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `playerPrefab` | 플레이어 프리팹 | string | — |
| `hostHasPlayer` | 호스트도 플레이 | bool | `true` |
| `maxPlayers` | 최대 인원 | int | `8` |

## GraphBehaviour

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `enabled` |  | bool | `true` |
| `graph` |  | string | — |

## Health (체력)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `maxHealth` | 최대 체력 | int | `100` |
| `current` | 현재 체력 | int | `100` |

## Light (라이트)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `type` | 종류 | LightType | `Point` |
| `color` | 색 | color | `1,1,1,1` |
| `intensity` | 강도 | float | `1` |
| `range` | 범위 | float | `10` |
| `spotAngle` | 스포트 각도 | float | `45` |
| `innerSpotAngle` | 스포트 안쪽 각도 | float | `30` |
| `width` |  | float | `1` |
| `height` |  | float | `0.6` |
| `length` |  | float | `1.5` |
| `radius` |  | float | `0.04` |
| `contactShadows` |  | bool | `false` |
| `castShadows` | 그림자 드리우기 | bool | `true` |
| `lightShafts` | 빛줄기 | bool | `false` |
| `lightShaftIntensity` | 빛줄기 강도 | float | `1` |

## LightProbeVolume (라이트 프로브 볼륨)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `size` | 크기 | vec3 | `10,4,10` |
| `countX` | X 개수 | int | `4` |
| `countY` | Y 개수 | int | `2` |
| `countZ` | Z 개수 | int | `4` |
| `intensity` | 강도 | float | `1` |

## LuaBehaviour

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `enabled` |  | bool | `true` |
| `script` |  | string | — |

## MeshRenderer (메시 렌더러)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `mesh` | 메시 | string | — |
| `material` | 머티리얼 | string | — |
| `bakeLightmap` | 라이트맵 굽기 | bool | `false` |
| `motionBlur` |  | bool | `true` |

## MorphTargets

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `names` |  | vector | — |
| `values` |  | vector | — |

## NavAgent

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `speed` |  | float | `3.5` |
| `acceleration` |  | float | `12` |
| `stoppingDistance` |  | float | `0.2` |
| `radius` |  | float | `0.4` |
| `avoidance` |  | bool | `true` |
| `faceMovement` |  | bool | `true` |
| `turnSpeed` |  | float | `540` |

## NavObstacle

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `shape` |  | NavObstacleShape | `Box` |
| `center` |  | vec3 | `0,0,0` |
| `size` |  | vec3 | `1,1,1` |
| `radius` |  | float | `0.5` |
| `height` |  | float | `2` |

## NavSurface

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `cellSize` |  | float | `0.25` |
| `agentRadius` |  | float | `0.4` |
| `agentHeight` |  | float | `1.8` |
| `maxSlope` |  | float | `45` |
| `stepHeight` |  | float | `0.4` |
| `showMesh` |  | bool | `true` |
| `showPaths` |  | bool | `true` |

## NetworkObject (네트워크 오브젝트)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `relevancy` | 관심 거리 | float | `0` |
| `destroyWithOwner` | 주인이 나가면 삭제 | bool | `true` |

## NetworkTransform (네트워크 트랜스폼)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `sendRate` | 초당 전송 횟수 | float | `30` |
| `ownerPredicted` | 주인 예측 | bool | `true` |
| `maxSpeed` | 최대 속도(치트 방지) | float | `20` |

## ParticleSystem (파티클 시스템)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `effect` | 효과 | string | — |
| `playOnStart` | 시작할 때 재생 | bool | `true` |
| `loop` | 반복 | ParticleLoop | `Effect` |
| `seed` | 난수 시드 | int | `0` |

## PhysicsMaterial (물리 재질)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `friction` | 마찰 | float | `0.6` |
| `bounciness` | 튀는 정도 | float | `0` |

## PlayerMove (플레이어 이동)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `speed` | 속도 | float | `5` |
| `jumpHeight` | 점프 높이 | float | `4.5` |

## PlayerStart (플레이어 시작 위치)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `order` | 순서 | int | `0` |

## PostProcessVolume (후처리 볼륨)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `unbound` | 범위 없음(장면 전체) | bool | `true` |
| `size` | 크기 | vec3 | `10,10,10` |
| `blendRadius` | 섞임 반경 | float | `2` |
| `blendWeight` | 섞임 비율 | float | `1` |
| `priority` | 우선순위 | int | `0` |
| `exposureCompensation` | 노출 보정 | float | `0` |
| `autoExposure` | 자동 노출 | bool | `false` |
| `autoMinEV` | 자동 노출 최소 EV | float | `-2` |
| `autoMaxEV` | 자동 노출 최대 EV | float | `2` |
| `adaptationSpeed` | 적응 속도 | float | `2` |
| `bloomIntensity` | 블룸 강도 | float | `1` |
| `vignette` | 비네트 | float | `0` |
| `vignetteSmoothness` | 비네트 부드러움 | float | `0.5` |
| `chromaticAberration` | 색수차 | float | `0` |
| `filmGrain` | 필름 그레인 | float | `0` |
| `lensFlare` | 렌즈 플레어 | float | `0` |
| `motionBlur` |  | float | `0` |
| `dofBlur` | 피사계 심도 흐림 | float | `0` |
| `dofFocusDistance` | 초점 거리 | float | `10` |
| `dofFocusRange` | 초점 범위 | float | `2` |
| `fogDensity` | 볼류메트릭 안개 농도 | float | `0` |
| `fogHeight` | 안개 높이 | float | `0` |
| `fogHeightFalloff` | 안개 높이 감쇠 | float | `0.2` |
| `fogAlbedo` | 안개 반사율 | color | `1,1,1,1` |
| `fogAnisotropy` | 안개 산란 방향성 | float | `0.6` |
| `fogDistance` | 안개 거리 | float | `64` |
| `fogLightScattering` | 안개 빛 산란 | float | `1` |

## QuestLogic (퀘스트 로직)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `questId` | 퀘스트 id | string | `q_intro` |

## Ragdoll (래그돌)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `active` | 켜기 | bool | `false` |
| `mass` | 질량 | float | `60` |
| `swingLimit` | 흔들림 한계 | float | `50` |
| `twistLimit` | 비틀림 한계 | float | `25` |
| `thickness` | 두께 | float | `1` |
| `blendTime` |  | float | `0.2` |
| `hitRoot` |  | string | `Spine` |
| `hitWeight` |  | float | `0.8` |
| `hitTime` |  | float | `0.35` |

## ReflectionProbe (반사 프로브)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `size` | 크기 | vec3 | `10,4,10` |
| `boxProjection` | 상자 투영 | bool | `true` |
| `intensity` | 강도 | float | `1` |

## Rigidbody (강체(3D 물리))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `type` | 종류 | RigidbodyType | `Dynamic` |
| `simulation` | 시뮬레이션 | PhysicsSimulation | `Auto` |
| `mass` | 질량 | float | `1` |
| `linearDamping` | 이동 감쇠 | float | `0.05` |
| `angularDamping` | 회전 감쇠 | float | `0.05` |
| `gravityScale` | 중력 배율 | float | `1` |
| `freezeRotation` | 회전 고정 | bool | `false` |
| `velocity` | 속도 | vec3 | `0,0,0` |
| `angularVelocity` | 회전 속도 | vec3 | `0,0,0` |

## Rigidbody2D (강체(2D 물리))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `type` | 종류 | RigidbodyType | `Dynamic` |
| `mass` | 질량 | float | `1` |
| `linearDamping` | 이동 감쇠 | float | `0` |
| `angularDamping` | 회전 감쇠 | float | `0.05` |
| `gravityScale` | 중력 배율 | float | `1` |
| `freezeRotation` | 회전 고정 | bool | `false` |
| `velocity` | 속도 | vec2 | `0,0` |
| `angularVelocity` | 회전 속도 | float | `0` |

## Rotator (회전기)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `speed` | 속도 | vec3 | `0,45,0` |

## SequencePlayer

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `sequence` |  | string | — |
| `playOnStart` |  | bool | `true` |
| `loop` |  | bool | `false` |
| `speed` |  | float | `1` |

## Sky (하늘)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `zenith` | 천정 색 | color | `0.16,0.32,0.62,1` |
| `horizon` | 지평선 색 | color | `0.62,0.7,0.8,1` |
| `ground` | 땅 색 | color | `0.2,0.18,0.16,1` |
| `intensity` | 강도 | float | `1` |
| `sunSize` | 해 크기 | float | `1.5` |
| `atmosphere` |  | bool | `false` |
| `timeOfDay` |  | float | `12` |
| `cloudCoverage` |  | float | `0.45` |
| `cloudDensity` |  | float | `1` |
| `cloudSpeed` |  | float | `6` |
| `windDirection` |  | float | `60` |

## Spline

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `closed` |  | bool | `false` |
| `snapToGround` |  | bool | `true` |
| `groundOffset` |  | float | `0` |

## SplineFollower

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `spline` |  | string | — |
| `speed` |  | float | `3` |
| `mode` |  | SplineFollowMode | `Loop` |
| `align` |  | bool | `true` |
| `startAt` |  | float | `0` |
| `heightOffset` |  | float | `0` |
| `playing` |  | bool | `true` |

## SplineMesh

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `shape` |  | SplineMeshShape | `Road` |
| `mesh` |  | string | `bdg:Cube` |
| `fit` |  | SplineMeshFit | `Repeat` |
| `width` |  | float | `4` |
| `thickness` |  | float | `0.2` |
| `segmentLength` |  | float | `1` |
| `material` |  | string | — |
| `collider` |  | bool | `true` |

## SplineScatter

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `prefab` |  | string | — |
| `mesh` |  | string | `bdg:Cylinder` |
| `spacing` |  | float | `3` |
| `sideOffset` |  | float | `0` |
| `randomOffset` |  | float | `0` |
| `randomYaw` |  | float | `0` |
| `align` |  | bool | `true` |
| `scale` |  | vec3 | `1,1,1` |
| `seed` |  | int | `1` |

## SpringBones

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `chains` |  | vector | — |
| `colliders` |  | vector | — |
| `weight` |  | float | `1` |

## Sprite

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `image` |  | string | — |
| `color` |  | color | `1,1,1,1` |
| `flipX` |  | bool | `false` |
| `flipY` |  | bool | `false` |
| `pixelsPerUnit` |  | float | `100` |
| `pivot` |  | vec2 | `0.5,0.5` |
| `layer` |  | int | `0` |
| `order` |  | int | `0` |
| `columns` |  | int | `1` |
| `rows` |  | int | `1` |
| `frame` |  | int | `0` |

## SpriteAnimator

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `clips` |  | vector | — |
| `clip` |  | string | — |
| `playOnStart` |  | bool | `true` |
| `speed` |  | float | `1` |

## SubtitleText

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `baseSize` |  | float | `40` |
| `hideWhenEmpty` |  | bool | `true` |

## Terrain (지형)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `asset` | 지형 에셋 | string | — |
| `collider` | 충돌체 | bool | `true` |
| `lodDistance` | LOD 거리 | float | `40` |
| `foliage` | 풀·나무 | bool | `true` |
| `wind` | 바람 | float | `1` |
| `brush` | 브러시 | TerrainBrush | `Raise` |
| `brushRadius` | 브러시 반지름 | float | `6` |
| `brushStrength` | 브러시 세기 | float | `0.5` |
| `brushLayer` | 브러시 레이어 | int | `0` |

## Tilemap

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `palette` |  | vector | — |
| `chunks` |  | vector | — |
| `tileSize` |  | float | `1` |
| `color` |  | color | `1,1,1,1` |
| `layer` |  | int | `0` |
| `order` |  | int | `0` |
| `collider` |  | bool | `true` |

## Transform (트랜스폼(위치·회전·크기))

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `position` | 위치 | vec3 | `0,0,0` |
| `rotation` | 회전 | vec3 | `0,0,0` |
| `scale` | 크기 | vec3 | `1,1,1` |

## UICanvas (UI 캔버스)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `referenceSize` | 기준 해상도 | vec2 | `1920,1080` |
| `matchHeight` | 높이 맞춤 비율 | float | `1` |
| `order` | 그리는 순서 | int | `0` |
| `visible` | 보이기 | bool | `true` |
| `closeOnBack` |  | bool | `false` |
| `pausesGame` |  | bool | `false` |
| `backOpens` |  | string | — |

## UIElement (UI 요소)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `kind` | 종류 | UIKind | `Text` |
| `anchor` | 앵커 | UIAnchor | `TopLeft` |
| `position` | 위치 | vec2 | `0,0` |
| `size` | 크기 | vec2 | `300,60` |
| `text` | 글자 | string | — |
| `fontSize` | 글자 크기 | float | `36` |
| `align` | 정렬 | UITextAlign | `Center` |
| `textColor` | 글자 색 | color | `1,1,1,1` |
| `color` | 바탕 색 | color | `0,0,0,0` |
| `fillColor` | 채움 색 | color | `0.35,0.8,0.4,1` |
| `value` | 값 | float | `1` |
| `placeholder` | 안내 글자 | string | — |
| `options` | 선택지 | string | — |
| `scroll` | 스크롤 | vec2 | `0,0` |
| `image` | 이미지 | string | — |
| `cornerRadius` | 모서리 둥글기 | float | `8` |
| `slice` | 9-slice 테두리 | float | `0` |
| `layout` | 자식 배치 | UILayout | `None` |
| `spacing` | 간격 | float | `8` |
| `padding` | 안쪽 여백 | float | `0` |
| `cellSize` | 칸 크기 | vec2 | `100,100` |
| `visible` | 보이기 | bool | `true` |
| `interactable` | 누를 수 있음 | bool | `true` |
| `bind` |  | string | — |
| `bindMax` |  | string | — |
| `bindFormat` |  | string | — |
| `onClick` |  | string | — |
| `onChanged` |  | string | — |
| `navigable` |  | bool | `true` |

## UIFit

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `minSize` |  | vec2 | `0,0` |
| `maxSize` |  | vec2 | `0,0` |
| `aspect` |  | float | `0` |
| `scaleContent` |  | bool | `false` |
| `designSize` |  | vec2 | `0,0` |
| `safeArea` |  | bool | `false` |
| `mask` |  | bool | `false` |

## UIHint

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `tooltip` |  | string | — |
| `delay` |  | float | `0.4` |

## UIList

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `items` |  | string | — |
| `itemHeight` |  | float | `48` |
| `tileWidth` |  | float | `120` |

## UILook

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `style` |  | string | — |
| `styleClass` |  | string | — |
| `gradient` |  | bool | `false` |
| `gradientColor` |  | color | `0,0,0,1` |
| `gradientAngle` |  | float | `90` |
| `outlineWidth` |  | float | `0` |
| `backgroundBlur` |  | float | `0` |
| `outlineColor` |  | color | `0,0,0,1` |
| `shadowColor` |  | color | `0,0,0,0` |
| `shadowOffset` |  | vec2 | `0,6` |
| `shadowBlur` |  | float | `12` |
| `corners` |  | vec4 | `-1,-1,-1,-1` |
| `knobColor` |  | color | `0,0,0,0` |
| `knobCorner` |  | float | `-1` |
| `knobOutlineWidth` |  | float | `-1` |
| `knobOutlineColor` |  | color | `1,1,1,1` |
| `knobDiamond` |  | bool | `false` |
| `font` |  | string | — |
| `textWeight` |  | float | `0` |
| `textGradient` |  | bool | `false` |
| `textGradientColor` |  | color | `1,0.6,0.1,1` |
| `textGradientAngle` |  | float | `90` |
| `textOutlineWidth` |  | float | `0` |
| `textOutlineColor` |  | color | `0,0,0,1` |
| `textShadowColor` |  | color | `0,0,0,0` |
| `textShadowOffset` |  | vec2 | `0,3` |
| `textShadowBlur` |  | float | `0` |
| `fillShape` |  | UIFillShape | `Right` |
| `fillImage` |  | string | — |
| `fillGradient` |  | bool | `false` |
| `fillGradientColor` |  | color | `1,0.85,0.2,1` |
| `fillGradientAngle` |  | float | `0` |
| `fillPadding` |  | float | `-1` |
| `arcStart` |  | float | `0` |
| `arcSweep` |  | float | `360` |
| `thickness` |  | float | `18` |
| `roundCaps` |  | bool | `false` |

## UIMotion

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `hoverColor` |  | color | `0,0,0,0` |
| `pressedColor` |  | color | `0,0,0,0` |
| `selectedColor` |  | color | `0,0,0,0` |
| `disabledColor` |  | color | `0,0,0,0` |
| `hoverScale` |  | float | `1` |
| `pressedScale` |  | float | `1` |
| `selectedScale` |  | float | `1` |
| `stateTime` |  | float | `0.1` |
| `appear` |  | UIAnim | `None` |
| `disappear` |  | UIAnim | `None` |
| `duration` |  | float | `0.25` |
| `delay` |  | float | `0` |
| `distance` |  | float | `80` |
| `ease` |  | UIEase | `Out` |
| `bump` |  | float | `0` |
| `shake` |  | float | `0` |
| `valueTime` |  | float | `0` |
| `ghost` |  | bool | `false` |
| `ghostColor` |  | color | `1,1,1,0.85` |
| `ghostDelay` |  | float | `0.5` |
| `ghostTime` |  | float | `0.35` |
| `unscaledTime` |  | bool | `true` |

## UIPress

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `repeatRate` |  | float | `0` |
| `repeatDelay` |  | float | `0.4` |
| `holdTime` |  | float | `0` |

## UIRange

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `min` |  | float | `0` |
| `max` |  | float | `100` |
| `step` |  | float | `1` |
| `low` |  | float | `25` |
| `page` |  | float | `0.2` |

## UIScreen

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `screen` |  | string | — |
| `openOnStart` |  | bool | `true` |

## Water

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `width` |  | float | `40` |
| `length` |  | float | `40` |
| `depth` |  | float | `10` |
| `waveHeight` |  | float | `0.25` |
| `waveLength` |  | float | `7` |
| `waveSpeed` |  | float | `1` |
| `direction` |  | float | `30` |
| `shallow` |  | color | `0.1,0.45,0.45,1` |
| `deep` |  | color | `0.005,0.05,0.09,1` |
| `clarity` |  | float | `4` |
| `foam` |  | float | `0.35` |
| `roughness` |  | float | `0.08` |
| `buoyancy` |  | float | `2` |
| `drag` |  | float | `2` |

## WorldSettings (월드 설정)

| 필드 | 한국어 | 타입 | 기본값 |
|---|---|---|---|
| `fog` | 안개 | bool | `false` |
| `fogColor` | 안개 색 | color | `0.62,0.7,0.8,1` |
| `fogDensity` | 안개 농도 | float | `0.02` |
| `fogStart` | 안개 시작 거리 | float | `0` |
| `exposure` | 노출 | float | `1` |
