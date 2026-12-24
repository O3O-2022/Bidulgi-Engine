# 8. 디버깅

[← 문서 처음](../README.md) · [이전: 시퀀서와 스플라인](07-sequencer-spline.md) · [다음: 패키지](09-packages.md)

로그 보기, 화면에 선 그리기, 실행 중 값 보기와 멈추기, 메모리 재기까지 에디터 안에서 합니다.

## 1. Console

아래 **Console** 탭: 정보·경고·오류 필터, **검색**, **묶기**(같은 줄을 개수로), **자동 스크롤**, **지우기**. 오류를 누르거나 줄을 두 번 누르면 그 파일·줄 또는 Graph 노드로 갑니다. 빌드 출력은 **Build Log** 탭.

<img src="../images/console.jpg" width="100%" alt="Console 탭">

## 2. 디버그 그리기

플레이 중에 Scene·Game 뷰 위에 선·상자·구·글자를 그립니다. 이름은 언어마다 같습니다.

```csharp
Debug.DrawSphere(pos, 1, Color.red, 2);      // 2초 동안
Debug.DrawLine(from, to); Debug.DrawText(pos, "여기");
```

Lua도 `Debug.DrawLine(from, to, color, duration)`, Graph는 `Api.Debug.DrawLine/Ray/Arrow/Box/Sphere/Capsule/Text`. 로그는 `Debug.Log`·`LogWarning`·`LogError`.

<img src="../images/debug-draw.jpg" width="100%" alt="플레이 중 물체 둘레에 그려진 초록 디버그 상자">

## 3. 실행 중 상태와 조건 멈춤

**실행 중 상태** 탭: 플레이 중 물체를 고르면 컴포넌트 값이 실시간으로 보입니다. 줄을 누르면 ★ 고정(다시 누르면 해제), **동작 변수**에 C#·Lua·Graph 변수.
**중단 조건**에 `Hero.Health.current < 20` 같은 식을 적고 **걸기**(Enter)하면 그 조건이 참이 되는 프레임에 게임이 멈춥니다. **해제**로 풉니다.

<img src="../images/runtime-state.jpg" width="100%" alt="실행 중 상태 탭과 플레이 중인 장면">

## 4. Profiler

**Profiler** 탭: 프레임 시간 그래프(16.7 ms 선), 메모리(텍스처·메시·렌더 타깃·오디오·스크립트·UI·프로세스)와 큰 에셋 8개. **캡처 저장**은 프로젝트 `Captures/`에, **마지막 캡처와 비교**는 직전 캡처와 차이를 보여 줍니다.

<img src="../images/profiler.jpg" width="100%" alt="Profiler 탭: 프레임 그래프와 메모리 막대">

## 5. C# 디버거 붙이기

따로 게임을 띄우지 않고 실행 중인 `BidulgiEditor.exe`에 .NET 디버거를 붙입니다. 스크립트를 Debug로 빌드하고 `.pdb`를 `.dll` 옆에 둡니다. Awake/Start를 잡으려면 `BDG_CSHARP_DEBUG_WAIT=60`으로 켜고 `Bidulgi.log`의 프로세스 번호로 붙습니다. 확인된 것은 netcoredbg이고, VS Code·Rider·Visual Studio 방법도 [C# 디버깅](../features/csharp-debugging.md)에 있습니다(중단점에 걸리면 에디터 전체가 멈춥니다).

<img src="../images/console.jpg" width="100%" alt="Console에서 오류 줄을 눌러 코드로 가기">

## 더 알아보기

[C# 디버깅](../features/csharp-debugging.md) · [쉬운 API: Debug](../features/easy-api.md)

---

[← 문서 처음](../README.md) · [이전: 시퀀서와 스플라인](07-sequencer-spline.md) · [다음: 패키지](09-packages.md)
