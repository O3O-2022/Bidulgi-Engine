# 1. 설치와 첫 프로젝트

[← 문서 처음](../README.md) · [다음: 에디터 둘러보기](02-editor-tour.md)

엔진을 빌드하고, 허브에서 템플릿으로 프로젝트를 만들고, 바로 플레이해 봅니다. 10분이면 됩니다.

**준비:** Windows, Visual Studio 2022(C++ 데스크톱), CMake 3.24 이상, Python 3, git. C# 스크립트를 쓰려면 .NET 8 SDK(없으면 C#만 빠지고 엔진은 빌드됩니다).

## 1. 엔진 빌드하고 켜기

```powershell
git clone https://github.com/O3O-2022/Bidulgi-Engine.git
cd Bidulgi-Engine
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
.\Bin\BidulgiEditor.exe
```

프로젝트 없이 켜면 **프로젝트 허브**가 열립니다. 왼쪽에 **프로젝트**(최근 목록·**열기…**), **새 프로젝트**, **프로젝트 없이 계속**이 있고 아래에 엔진 버전이 보입니다.

<img src="../images/hub-new-project.jpg" width="100%" alt="프로젝트 허브: 왼쪽 메뉴와 새 프로젝트 화면">

## 2. 템플릿 고르기

**새 프로젝트**를 누르면 템플릿 카드 9개가 나옵니다: 빈 프로젝트, 기본 3D, 기본 2D, 1인칭 슈팅, 3인칭 액션, 2D 플랫포머, 픽셀 점프, 웹 러너, 멀티플레이 아레나.
이 안내서는 **1인칭 슈팅**으로 따라 합니다. 게임 템플릿은 바로 플레이할 수 있는 작은 게임입니다.

<img src="../images/hub-cards.jpg" width="100%" alt="템플릿 카드 9개, 1인칭 슈팅이 선택됨">

## 3. 이름·위치 정하고 만들기

**이름**과 **위치**(기본 `문서\Bidulgi Projects`, **찾아보기…** 로 바꿈)를 적고 **만들기**를 누릅니다. "만드는 중…"이 뜨고, 게임 템플릿은 C# 스크립트까지 빌드한 뒤 에디터가 열립니다.

<img src="../images/hub-create.jpg" width="100%" alt="이름, 위치, 찾아보기, 만들기 버튼">

## 4. 에디터가 열리면

처음 한 번은 **6단계 튜토리얼**이 나옵니다(카메라 움직이기 → 물체 고르기 → 물체 추가 → 플레이 → 저장). 하라는 동작을 하면 저절로 넘어가고, **다음**·**건너뛰기**로 넘길 수도 있습니다.
허브로 돌아가려면 **File > 프로젝트 허브**.

<img src="../images/editor-main.jpg" width="100%" alt="FPS 템플릿이 열린 에디터">

## 5. 플레이

위쪽 가운데 **▶ 플레이**를 누르거나 **Ctrl+P**(Unreal 방식은 Alt+P). 버튼이 **■ 정지**로 바뀝니다. 일시정지는 Ctrl+Shift+P, 한 프레임 진행은 Ctrl+Alt+P.
플레이 중에 바꾼 값은 정지하면 되돌아갑니다. 남길 값은 정지 뒤 배너에서 고릅니다.

<img src="../images/play-bar.jpg" width="420" alt="플레이, 옵션, 일시정지, 한 프레임, 시간 배율 버튼">

<img src="../images/play.jpg" width="100%" alt="플레이 중인 FPS 템플릿: 노란 테두리와 HUD">

## 6. (선택) 명령줄로 만들기

허브 대신 `bdg`로도 만듭니다. 만든 폴더를 허브의 **열기…** 로 엽니다.

```powershell
.\Bin\bdg.exe new MyGame --template fps   # basic3d · basic2d · empty · fps · platformer2d · thirdperson · arena · webrunner · pixelhop
```

<img src="../../docs-media/svg/cli-demo.svg" width="100%" alt="bdg new, query, set --dry-run, shot을 차례로 실행하는 터미널">

## 더 알아보기

[프로젝트 생성·열기·템플릿](../features/projects-and-templates.md) · [빌드 안내 (QUEUE §0)](../QUEUE.md)

---

[← 문서 처음](../README.md) · [다음: 에디터 둘러보기](02-editor-tour.md)
