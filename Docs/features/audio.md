# 오디오 (6-3)

작성 2026-11-25. [miniaudio](https://miniaud.io) 0.11.26(퍼블릭 도메인 / MIT-0, `ThirdParty/miniaudio`)로 소리를 냅니다. 엔진 API에는 miniaudio 형식이 드러나지 않습니다(`Engine/Audio/Audio.h`).

## 컴포넌트 (유니티식)

| 컴포넌트 | 필드 |
|---|---|
| **AudioSource** | `clip`(Assets 기준 경로 또는 파일 이름, .wav·.mp3·.flac), `group`(믹서 그룹, 기본 Effects), `volume`, `pitch`, `loop`, `playOnStart`(기본 켬), **3D**: `spatial`(기본 켬), `minDistance`(이 거리 안은 최대 음량), `maxDistance`(이 거리 밖은 더 작아지지 않음), `rolloff`(Inverse·Linear·Exponential), `rolloffFactor`. 함수 `Play()`·`Stop()`(Callable: 스크립트·Graph에서) |
| **AudioListener** | `volume`. 보통 카메라에 붙임. 없으면 **첫 Camera**가 듣는 사람 |

플레이 모드(에디터의 Play, 빌드한 게임)에서:
- `playOnStart` 소스는 시작하자마자, 플레이 중에 생긴 오브젝트(Spawn)의 소스도 생기자마자 재생.
- 3D 소스는 매 프레임 오브젝트 위치를 따라가고, 듣는 사람의 위치·방향으로 **거리 감쇠와 좌우 패닝**(도플러는 끔).
- Inspector에서 바꾼 `volume`·`pitch`는 재생 중인 소리에 바로 반영. 오브젝트를 지우면 그 소리가 멈춤.
- **일시정지**하면 소리도 멈췄다가 이어지고, **정지(Stop)**하면 모든 소리가 끝남.

## 믹서 그룹

`Master` 아래 기본 그룹 `Music`·`Effects`·`Voice`·`UI`·`Ambient`. 더 필요하면 `ProjectSettings/AudioMixer.json`:

```json
{"groups":[{"name":"Footsteps","parent":"Effects","volume":0.7},{"name":"Music","volume":0.8}]}
```

그룹 음량은 부모 그룹 음량과 곱해집니다(Footsteps = Master × Effects × Footsteps). 모르는 그룹 이름의 소리는 Effects로.

## 프로젝트 설정 (`audio.*`)

| 설정 | 동작 |
|---|---|
| `sampleRate` | 출력 샘플 레이트(기본 48000) |
| `masterVolume` | 전체 음량 |
| `playInBackground` | 끄면(기본) **빌드한 게임** 창이 포커스를 잃었을 때 소리를 끔. 에디터는 항상 들림 |

## C# (쉬운 API)

```csharp
Audio.Play("Shot.wav");                                           // 2D
Audio.Play("Boom.wav", at: transform.Position, volume: 0.8f);     // 3D: 그 자리에서 (minDistance·maxDistance도 줄 수 있음)
Sound music = Audio.Play("Theme.mp3", group: "Music", loop: true);
music.Stop();  bool on = music.Playing;
Audio.SetGroupVolume("Music", 0.3f);  float v = Audio.GroupVolume("Music");
Audio.StopAll();
Get<AudioSource>().Play();                                        // 컴포넌트도 그대로 (생성된 바인딩)
```

- 없는 소리 파일은 예외가 아니라 경고 + `Sound.None`(`Playing == false`) — [easy-api](easy-api.md) 원칙 3.
- 스크립트 요청: `audio.play`·`audio.stop`·`audio.playing`·`audio.stopall`·`audio.volume`(Undo·로그 없음, 게임 상태).

## 장치가 없을 때 (CI, 자동 검사)

출력 장치가 없거나 `BDG_AUDIO_NULL=1`이면 장치 없이 돌고, 매 프레임 게임 시간만큼 **섞어서 소리 크기(RMS·피크)를 잽니다**. 자동 검사는 이것으로 "들립니다": 스피커 없이도 소리가 나는지, 멀어지면 작아지는지 확인.

## 빌드

`bdg build`는 장면의 `AudioSource.clip`이 가리키는 파일을 다른 에셋처럼 묶고(참조를 따라감), 사전 검사(7-4b)는 없는 소리 파일을 `[오류] 에셋 · … AudioSource.clip — 소리 파일 '…'가 프로젝트에 없음`으로 알려 줍니다.

## 자동 검사

- 단위 테스트(`Tests/AudioTests.cpp`): 사인파 WAV를 만들어 장치 없이 재생 — 2D 음량, 같은 소리 1 m vs 30 m(30 m가 1/5 미만), 그룹 음량 0이면 무음, 그룹 추가, 일시정지·재개, 짧은 소리는 끝나면 사라짐, 없는 파일 오류.
- `BDG_AUDIO_TEST=1` + `BDG_SCRIPT_ASSEMBLIES=<Managed>/Bidulgi.Samples.dll`: 카메라(AudioListener)와 2 m 앞 3D 소스 → 플레이하면 바로 들림, 40 m로 옮기면 작아짐, 일시정지 무음·재개, C# `AudioProbe`(Audio.Play 2D·3D, 그룹 음량, 없는 파일, AudioSource.Play), 정지하면 0개 → `audio test: plays=1 distance=1 pause=1 csharp=1 stopped=1`.

## 남은 것

- 사운드 큐(언리얼식 노드: 랜덤·믹서·모듈레이터·감쇠), 덕킹·스냅샷, .ogg(stb_vorbis), 스트리밍 음악의 크로스페이드.
- 에디터 안에서 미리 듣기(Project 패널·Inspector), 씬 뷰에 소리 범위(min/max) 원 표시.
- 상수 자동 생성(`Sounds.Shot`) — 4-4c의 남은 항목과 함께.

## 구현 현황: 소리 가림과 울림 (AUD-1)

물리 광선으로 벽 뒤 소리를 먹먹하게 하고, 주변 크기로 울림을 정합니다. 새 라이브러리 없이 miniaudio의 노드 그래프에 직접 만든 필터 노드를 끼웠고(`Engine/Audio/AudioDsp.{h,cpp}`), 3D(공간) 소리에만 적용됩니다. 음악과 UI 소리(2D)는 그대로입니다.

- **가림**: 플레이 중 듣는 사람(AudioListener, 없으면 첫 카메라)에서 각 3D `AudioSource`까지 광선 다섯 개(소리 가운데와 그 둘레 0.4 m의 네 점)를 쏘아 막힌 비율(0~1)을 잰다. 그 값이 저역 통과 필터의 차단 주파수(22 kHz → 700 Hz, 옥타브 단위로 고르게)와 볼륨(최대 −45 %)을 정한다. 소리의 `occlusion`을 끄면 그 소리는 가리지 않는다. 광선은 초당 20번씩 소리 여덟 개까지 돌아가며 쏘고, 값은 약 60 ms에 걸쳐 부드럽게 따라가서 딱 소리가 나지 않는다.
- **울림**: 모든 3D 소리가 보내는 방 하나(Freeverb 계열: 빗살 필터 8개와 올패스 4개)가 있다. 듣는 사람 둘레로 광선 16개(위·아래·옆·대각선)를 40 m까지 쏘아 평균 길이로 울림 길이를, 부딪힌 광선의 비율로 울림 양을 정한다(트인 곳은 거의 0, 닫힌 방은 최대). 울림 길이(RT60, 소리가 60 dB 줄어드는 데 걸리는 시간)는 `roomSize` 0.1이 약 0.6초, 0.5가 약 1.1초, 0.9가 약 3.6초다(검사에서 잰 값). 0.2초마다 다시 잰다.
- **소리 구역**: `AudioZone` 컴포넌트(상자 크기, `roomSize`, `wet`, `damping`, `priority`). 듣는 사람이 상자 안에 있으면 광선으로 잰 값 대신 손으로 정한 값을 쓴다. 겹치면 priority가 높은 것, 같으면 작은 상자.
- 스크립트: `AudioSource.occlusion` 켜기/끄기, `AudioZone` 값은 다른 컴포넌트와 같이 C#, Lua, Graph에서 읽고 쓴다.
- 한계: 울림은 소리마다 양을 따로 정하지 않고(보내는 양은 같다) Master 그룹으로 나간다. 소리가 보내는 방에는 그룹 볼륨이 적용되지 않는다. 가림은 물체 두께나 재질을 보지 않는다(막힌 광선의 수만).
- 검사(`Tests/AudioTests.cpp`, 소리 장치 없이 렌더링한 표본으로 잰다): 벽 뒤 소리의 높은 주파수 에너지가 1/10 이하, 큰 방의 꼬리가 작은 방보다 2배 이상, 가림과 방 크기가 바뀌는 동안 표본 사이의 큰 튐이 없음, 닫힌 6 m 방과 36 m 홀에서 광선이 방 크기를 구분함, 구역이 값을 덮어씀.
