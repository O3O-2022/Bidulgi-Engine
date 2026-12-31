# 4. 애니메이션

[← 문서 처음](../README.md) · [이전: 첫 게임 만들기](03-first-game.md) · [다음: Graph 비주얼 스크립팅](05-graph.md)

**Animation** 작업 공간에서 언리얼식으로 애니메이션을 고칩니다. 왼쪽 Skeleton, 가운데 Scene, 아래 Timeline, 오른쪽 Details입니다.

**준비:** Animator와 스킨 모델이 있는 물체(3인칭 템플릿의 주인공 등)를 고른 상태.

## 1. 관절 키 — 원본 위에 덮어쓰기

도구줄에서 클립을 고르고, Skeleton 트리나 관절 점을 눌러 뼈를 고른 뒤 **E**(회전)·**W**(이동)로 움직이고 **K**를 누릅니다. 키는 원본을 바꾸지 않는 **추가 레이어**(`.animedit`)에 들어갑니다.
레이어 드롭다운, `-`/`+`(무게 10%씩), **뮤트**, **+레이어**. 다 되면 **새 클립으로 굽기** → `Anim/<모델>_<클립>_Edited.anim`. Space 재생, Delete 키 지우기, Ctrl+Z 되돌리기.

<img src="../images/anim-keys.jpg" width="100%" alt="Animation 작업 공간: 머리 관절을 고르고 회전 기즈모로 키를 넣는 중">

## 2. 몽타주와 섹션

메뉴나 Details의 **새 몽타주 만들기** → `.montage`. **+섹션**으로 구간을 나누고 **섹션 반복**(`next`)으로 이어 붙입니다. Details에서 Clip, Slot, From Bone, Blend In/Out, Rate를 정합니다. Section 줄을 오른쪽 클릭해도 추가·반복·삭제가 됩니다.

<img src="../images/animation-montage.jpg" width="100%" alt="몽타주 타임라인: 섹션과 Notify 트랙">

## 3. Notify와 Notify State

트랙을 오른쪽 클릭 → **노티파이 추가…**(소리·이펙트·이벤트, 한 순간) 또는 **노티파이 스테이트 추가…**(트레일·반복 소리·`window`·직접 만든 C# 클래스, 구간). **+ 트랙**으로 줄을 늘리고, 끌어서 옮기고, 구간 끝을 끌어 늘립니다.
코드에서 구간을 읽을 때: `animator.IsNotifyStateActive("HitWindow")`. 직접 만들 때: `class X : AnimNotifyState`(`NotifyBegin/Tick/End`).

<img src="../images/anim-notify.jpg" width="100%" alt="플레이 중 Notify State 구간이 실행되며 팔 궤적이 그려짐">

## 4. Anim Graph — 상태 머신

**Anim Graph** 탭: 도구줄의 그래프 드롭다운, **+ 상태**, **+ 노드**, F로 맞추기. 빈 곳을 오른쪽 클릭해 상태·컨듀잇·하위 상태 머신을 만들고, 상태 가장자리에서 다른 상태로 끌면 전이가 생깁니다. 전이의 동그라미를 눌러 Rule·Blend·Curve를 정하고, 아무것도 고르지 않으면 Details에 **Parameters**가 나옵니다.
파일은 `.animgraph`, 컴포넌트는 `AnimGraph`. 3인칭 템플릿에 `Assets/Anim/Hero.animgraph`가 있습니다.

<img src="../images/animgraph.jpg" width="100%" alt="Anim Graph 상태 머신: 상태와 전이">

## 5. IK와 래그돌

Anim Graph 메뉴의 **FABRIK 체인**, **발 디딤 (경사·계단)** 노드로 IK를 겁니다(Details에서 뼈·목표·길이·Max Step·Max Tilt·Alpha). 발 IK는 `AnimatorIK` 컴포넌트(`alignFeet`)로도 됩니다.
래그돌은 `Ragdoll` 컴포넌트. 뼈를 고르고 Details의 Ragdoll 칸에서 **뼈 설정 만들기**, 코드에서 `Ragdoll.Enable(obj)`·`BlendTo`·`Hit`. 3인칭 템플릿에서는 **K**(패드 X)로 쓰러집니다. 흔들리는 머리카락·옷자락은 `SpringBones`.

<img src="../images/ik-ragdoll.jpg" width="100%" alt="경사에서 발을 맞추는 캐릭터와 쓰러진 래그돌">

## 더 알아보기

[애니메이션 설계](../features/animation.md) · [시퀀서에서 몽타주 쓰기](07-sequencer-spline.md)

---

[← 문서 처음](../README.md) · [이전: 첫 게임 만들기](03-first-game.md) · [다음: Graph 비주얼 스크립팅](05-graph.md)
