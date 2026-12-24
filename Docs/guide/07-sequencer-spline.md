# 7. 시퀀서와 스플라인

[← 문서 처음](../README.md) · [이전: UI 디자이너](06-ui-designer.md) · [다음: 디버깅](08-debugging.md)

**시퀀서**로 컷신을, **스플라인**으로 길·울타리·카메라 경로를 만듭니다. 둘 다 텍스트 파일이고 함께 쓸 수 있습니다.

## 1. 시퀀스 열기

Level 작업 공간 아래 **Sequencer** 탭. 도구줄: 시퀀스 드롭다운(열기·새로 만들기·닫기), 이전 프레임, 재생·정지(Space), 다음 프레임, 시간, **K**, **+ 트랙**, Dope Sheet / Curve 보기. 파일은 `.sequence`(JSONL).

<img src="../images/sequencer.jpg" width="100%" alt="Sequencer 탭: Mover Transform, Camera Cut, Door Event 트랙">

## 2. 트랙과 키

**+ 트랙**: Transform, 필드…, 애니메이션, 소리, 이펙트, 이벤트, 카메라 컷, 하위 시퀀스. 물체를 고르고 뷰포트나 Inspector에서 바꾼 뒤 **K**를 누르면 키가 들어갑니다(Transform 트랙이 없으면 생김).
줄을 오른쪽 클릭해 구간·키 추가, 트랙 이름을 오른쪽 클릭해 음소거·삭제. Ctrl+휠 확대, Shift+휠 이동. 미리 보기로 바뀐 값은 닫기·플레이·저장 때 원래대로 돌아갑니다.

<img src="../images/sequencer.jpg" width="100%" alt="키와 이벤트 구간, 오른쪽 Details에 Event 이름">

## 3. 게임에서 틀기

**SequencePlayer** 컴포넌트(`sequence`, `playOnStart`, `loop`, `speed`)를 붙이거나 C# `Sequence.Play(director)`·`Stop`·`Pause`·`SetTime`. 끝나면 `void OnSequenceFinished(string sequence)`. 이벤트 구간은 같은 이름의 C# 메서드나 Graph 이벤트를 부릅니다.

<img src="../images/play.jpg" width="100%" alt="플레이 중인 장면">

## 4. 스플라인 그리기

**N**(또는 Tools ▾ > Spline). 아무것도 안 고른 상태에서 클릭하면 "Spline" 물체가 생기고 점이 찍힙니다. Alt+끌기로 곡선 위에 점 끼워 넣기, 점 끌기로 옮기기, 핸들 끌기로 모양. 점 줄의 `Auto Bezier Linear`, `배치`, `Loop`, `Roll −/+`, `Scale −/+`, `점 삭제`. 땅에 붙이려면 Inspector의 `snapToGround`.

<img src="../images/spline.jpg" width="100%" alt="Scene 뷰의 스플라인 점과 핸들, 그 위의 길">

## 5. 길 깔기·뿌리기·따라가기

- **SplineMesh**: `Road`·`Pipe`·`Mesh`(`Stretch`/`Repeat`), `width`, `thickness`, `segmentLength`, `collider`(기본 켬)
- **SplineScatter**: `배치` 버튼. `spacing`, `sideOffset`, `randomOffset`, `randomYaw`, `align`, `scale`, `seed` (최대 500개)
- **SplineFollower**: `spline`, `speed`, `mode` Once/Loop/PingPong, `align`, `startAt`, `heightOffset`

<img src="../images/spline.jpg" width="100%" alt="SplineMesh로 깔린 길과 Inspector의 Spline 설정">

## 6. 카메라 경로

시퀀서에서 **+ 트랙 → 스플라인 경로 (카메라 이동)**, 줄을 오른쪽 클릭해 **경로 구간 추가…** 로 스플라인을 고릅니다. 카메라 컷 트랙과 함께 쓰면 컷신 카메라가 곡선을 따라 움직입니다.

<img src="../images/sequencer.jpg" width="100%" alt="카메라 컷 트랙이 있는 시퀀서">

## 더 알아보기

[시퀀서 설계](../features/sequencer.md) · [스플라인 설계](../features/spline.md)

---

[← 문서 처음](../README.md) · [이전: UI 디자이너](06-ui-designer.md) · [다음: 디버깅](08-debugging.md)
