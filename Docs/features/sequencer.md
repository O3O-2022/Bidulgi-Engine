# 시퀀서 (컷신·연출 타임라인)

> **한눈에 보기** — 장면 오브젝트에 묶인 트랙으로 컷신과 연출을 만드는 타임라인입니다(언리얼 Level Sequencer 방식). 아래 패널의 **Sequencer** 탭에서 편집합니다.
>
> 따라 하기: [시퀀서와 스플라인 안내서](../guide/07-sequencer-spline.md)

<img src="../images/sequencer.jpg" width="100%" alt="Sequencer 탭: 트랜스폼·카메라 컷·이벤트 트랙">


큐 7-2. 언리얼 **Level Sequencer**처럼 장면 오브젝트에 묶인 트랙으로 컷신과 연출을 만듭니다. 코드: `Engine/Sequencer/`(형식·평가·재생), `Engine/Runtime/SequencerEditor.*`(패널), C# `Scripting/Bidulgi.Scripting/Sequence.cs`.

## 언리얼 이름 대응표

| 언리얼 | 비둘기 | 비고 |
|---|---|---|
| Level Sequence 에셋 | `.sequence` (JSONL) | 첫 줄 `{"sequence":1,"length":6,"fps":30}`, 트랙 한 줄씩 |
| Sequencer 창 | **Sequencer** 패널 (Level 배치, Project·Console 옆 탭) | |
| Transform Track | `transform` | 채널 9개 pos·rot·scl (회전은 도) |
| Property Track | `field` | 아무 컴포넌트 필드: 숫자·색(배열)·참거짓 (`"field":"Light.color"`) |
| Animation Track | `anim` | 클립 이름 또는 `.montage` |
| Audio Track | `audio` | 소리 파일 |
| (Niagara) 파티클 | `effect` | `.vfx`를 오브젝트 위치에 |
| Camera Cut Track | `camera` | 섹션마다 카메라 오브젝트, `blend`초 동안 앞 컷에서 부드럽게 |
| Event Track | `event` | 섹션 `name` = 부를 C# 메서드 / 그래프 이벤트 |
| Subsequence Track | `sub` | 다른 `.sequence`, `offset` |
| Key / Auto·Linear·Constant·Cubic(User) 탄젠트 | 키 보간 자동·선형·상수·베지어 | 키의 보간은 그 키 **다음** 구간 |
| Curve Editor / Dope Sheet | 도구줄의 커브·도프시트 보기 | |
| Restore State | 항상 켜짐 | 미리보기는 저장된 장면에 남지 않음 |
| Level Sequence Actor (Auto Play, Loop, Play Rate) | `SequencePlayer` 컴포넌트 (playOnStart·loop·speed) | |
| `SequencePlayer->Play/Stop/Pause/SetPlaybackPosition`, OnFinished | C# `Sequence.Play/Stop/Pause/SetTime(gameObject)`, `void OnSequenceFinished(string sequence)` | 그래프는 같은 이름의 이벤트 |

## 편집기

**Level** 워크스페이스 아래쪽 **Sequencer** 탭 (Unreal식 배치 규칙: 아이콘 한 줄 도구줄, 자리가 모자라면 **»**, 화면 글은 한국어, 엔진 용어는 영어 + 툴팁에 한국어).

- **도구줄**: 시퀀스 드롭다운(열기·새로 만들기·닫기) · 이전 프레임 · 재생/정지(Space) · 다음 프레임 · 시간 · 키 추가(K) · **+ 트랙** 드롭다운 · 도프시트 / 커브 보기.
- **+ 트랙**: 고른 오브젝트의 Transform · 필드…(숫자·색·참거짓 필드 목록) · 애니메이션 · 소리 · 이펙트 · 이벤트, 그리고 카메라 컷 · 하위 시퀀스.
- **키 넣기**: 오브젝트를 고르고 뷰포트나 Inspector에서 바꾼 뒤 **K**. Transform 트랙이 없으면 만들어지고, 그 오브젝트의 필드 트랙도 함께 키가 들어갑니다. 키는 FPS 칸(기본 30)에 맞춰집니다.
- **도프시트**: 왼쪽은 이름 있는 트랙(`Mover · Transform`, `Camera Cut`, `Door · Event`), 오른쪽 레인에 키(◆)와 섹션(막대; 카메라 컷의 블렌드는 비스듬한 선). 키·섹션을 끌어 옮기고, 섹션 양 끝을 끌어 길이를 바꿉니다. 레인을 오른쪽 클릭 → 섹션 추가(카메라는 카메라 목록, 하위 시퀀스는 시퀀스 목록) · 키 추가/삭제 · 트랙 삭제. 트랙 이름 오른쪽 클릭 → 뮤트·삭제.
- **커브**: 도프시트에서 고른 Transform·필드 트랙의 채널을 곡선으로. 키를 끌어 시간·값을 바꾸고, 키를 오른쪽 클릭해 보간(자동·선형·상수·베지어), 고른 키의 탄젠트 손잡이를 끌면 베지어가 됩니다.
- **Details**(패널 오른쪽): 고른 키(Time·Value·Interp), 섹션(Start·End·Asset/Target/Name·Blend·Offset), 트랙(Name·Mute), 아무것도 안 고르면 시퀀스(Length·FPS). 패널이 좁으면 숨고 타임라인이 자리를 씁니다.
- 눈금 클릭·끌기 = 시간 이동, Ctrl+휠 = 확대/축소, Shift+휠 = 좌우, 휠 = 트랙 위아래. Delete = 고른 키·섹션·트랙 삭제. 모든 편집은 `animasset` 명령 하나라 Ctrl+Z / Ctrl+Y.

## 미리보기와 "restore state"

시간을 옮기거나 재생하면 시퀀스 값이 장면에 바로 쓰입니다(Inspector에도 보임). 이때 **바꾼 값마다 원래 값을 처음 한 번 기억**해 두고, 다음 때 그대로 되돌립니다:

- 시퀀스를 닫거나 다른 시퀀스를 열 때
- **플레이**를 시작할 때 (게임은 장면 자기 값에서 시작)
- 장면을 **저장**할 때 (저장 직전에 되돌리고 저장 뒤 다시 미리보기) → 저장 파일에 시퀀스 값이 들어가지 않음

카메라 컷은 장면을 바꾸지 않고 **Game 뷰가 보는 카메라**만 바꿉니다(`SequenceCamera()`, 블렌드는 위치·방향·FOV를 부드럽게). 애니메이션 트랙은 편집기에서 미리보기 포즈로 보입니다.

## 게임에서

`SequencePlayer` 컴포넌트를 아무 오브젝트에 붙이고 `sequence`를 고릅니다. 플레이 중에는 섹션이 시작될 때 이벤트(그 오브젝트의 C# 메서드와 그래프 이벤트, `{"name":...}`), 소리, 이펙트, 애니메이션(`CrossFade` 또는 `PlayMontage`)이 한 번씩 불리고, 키 값과 카메라 컷이 매 프레임 적용됩니다. 끝나면 마지막 값은 남고(Unreal의 Keep State) Game 카메라는 원래대로, `OnSequenceFinished`가 불립니다.

```csharp
public class Gate : Behaviour {
  [Edit] public GameObject director;
  void OnTriggerEnter(Collision c) => Sequence.Play(director);
  void Open(string name) => Debug.Log("문이 열립니다");             // 이벤트 섹션 "Open"
  void OnSequenceFinished(string sequence) => Debug.Log($"{sequence} 끝");
}
```

## 검사

- 단위 테스트 `Tests/SequencerTests.cpp`: 곡선(선형·상수·자동: 끝과 꼭짓점이 평평, 넘침 없음, 단조 유지·베지어 탄젠트), JSONL 왕복, restore state(미리보기 → 되돌리면 원래 값 그대로), 카메라 컷 시간·블렌드, 섹션 통과(하위 시퀀스 포함), `SequencePlayer` 실행(재생·일시정지·SetTime·끝).
- `BDG_SEQUENCER_TEST`(CI, UI 배율 1과 2.5): 시퀀스 메뉴로 새로 만들기 → K(0초) → 2초에 이동 + K → 카메라 컷·이벤트 트랙(이벤트 섹션은 레인 오른쪽 클릭) → 1초·1.25초로 이동해 위치와 카메라 블렌드 확인 → `SequencePlayer`로 플레이(이벤트가 1.5초에) → 닫으면 장면이 처음 그대로. `BDG_SEQ_SHOT=1`은 스크린숏용으로 멈춤.

**남은 것**: 오디오의 편집기 미리듣기, 트랙 그룹(폴더)·여러 오브젝트 바인딩(스포너블), 키 여러 개 상자 선택, 커브 정규화 보기, 섹션 이징 곡선, 빌드한 게임에서 `.sequence` 읽기 확인.
