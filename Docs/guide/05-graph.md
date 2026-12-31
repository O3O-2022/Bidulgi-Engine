# 5. Graph 비주얼 스크립팅

[← 문서 처음](../README.md) · [이전: 애니메이션](04-animation.md) · [다음: UI 디자이너](06-ui-designer.md)

코드 없이 노드를 이어 게임 동작을 만듭니다. 그래프는 `.graph`(JSONL) 텍스트 파일이라 git diff가 되고 AI도 고칠 수 있습니다.

## 1. 그래프 열기·만들기

**Graph** 탭을 누르고 위쪽 **그래프 선택…** 에서 프로젝트의 `.graph`를 고르거나 **새 그래프 만들기**(`NewGraph.graph`, `NewGraph2.graph` …). 저장은 **저장** 버튼이나 Ctrl+S, 되돌리기는 Ctrl+Z.

<img src="../images/graph-running.jpg" width="100%" alt="플레이 중인 Graph 작업 공간: 지나간 선이 굵게 보이고 값이 표시됨">

## 2. 노드 놓고 잇기

빈 곳을 오른쪽 클릭 → 검색 → 고르기. 목록에는 기본 노드(`Event.Start/Update/OnCollisionEnter…`, `Branch`, `For`, `Set`, `Log`, `Expr`), 리플렉션된 모든 함수·필드, 쉬운 API(`Api.Game.*`, `Api.Audio.*`, `Api.Physics.*`, `Api.UI.*`, `Api.Debug.Draw*` …)가 있습니다.
오른쪽 점(▶ 실행, ● 값)에서 왼쪽 점으로 끌면 와이어가 생깁니다. 휠 확대, 가운데·오른쪽 끌기 또는 Space+끌기로 이동, F 맞추기, Delete 지우기, **정렬** 자동 배치.

<img src="../images/graph-nodes.jpg" width="100%" alt="Update 이벤트에서 Health.Damage로 실행 와이어, Expr에서 amount로 값 와이어">

## 3. 식 넣기

값 칸을 눌러 식을 칩니다(Enter 확정, Esc 취소): `speed*dt`, `self.position + vec3(0, y, 0)`. 쓸 수 있는 함수: `sin cos abs min max clamp lerp vec3 x y z len distance dot str num`. 비교·논리는 `Op.<`, `Op.And` 같은 노드로도 됩니다.

<img src="../images/graph-nodes.jpg" width="100%" alt="Expr 노드의 v 칸에 3 + 4가 들어 있음">

## 4. C++·C# 함수를 노드로

C++ `BFUNCTION(Callable)`(C# `[Callable]`, Lua `bdg.export`)을 붙인 함수는 `Health.Damage` 같은 노드가 됩니다. `BFUNCTION(Pure)`는 값 노드, `BPROPERTY(Edit)`는 Get/Set 노드. 명령줄에서 확인:

```powershell
bdg nodes Damage
bdg call player Health.Damage 30
```

<img src="../images/graph-nodes.jpg" width="100%" alt="C++ 함수 Health.Damage가 노드로 보임">

## 5. 물체에 붙여 실행

물체에 **GraphBehaviour** 컴포넌트를 붙이고 `graph`에 파일을 고르면 플레이와 빌드한 게임에서 돕니다. 깨진 노드는 빨갛게 표시되고 나머지는 그대로 돕니다.

<img src="../images/play.jpg" width="100%" alt="플레이 중인 장면">

## 더 알아보기

[비주얼 스크립팅 설계](../features/visual-scripting.md) · [스크립팅 구조](../architecture/scripting.md)

---

[← 문서 처음](../README.md) · [이전: 애니메이션](04-animation.md) · [다음: UI 디자이너](06-ui-designer.md)
