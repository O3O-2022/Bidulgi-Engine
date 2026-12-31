# 2. 에디터 둘러보기

[← 문서 처음](../README.md) · [이전: 설치와 첫 프로젝트](01-install.md) · [다음: 첫 게임 만들기](03-first-game.md)

에디터 화면의 각 부분이 무엇을 하는지 한 장으로 봅니다. 배치와 조작은 유니티, 도구 밀도는 언리얼, 작업 공간 전환은 블렌더 방식입니다.

## 1. 화면 구성

| 번호 | 이름 | 하는 일 |
|---|---|---|
| 1 | **메뉴 바** | File · Edit · Assets · GameObject · Component · Build · Window · Help |
| 2 | **작업 공간 탭** | Level · Graph · Animation · UI Designer · Scripting. 작업 공간마다 패널 배치가 따로 저장됩니다 |
| 3 | **플레이 도구줄** | 플레이·정지, ▾(Net Mode·플레이어 수), 일시정지, 한 프레임, 시간 배율 |
| 4 | **Hierarchy** | 장면의 물체 트리. `+`로 추가, 검색, 끌어서 부모 바꾸기 |
| 5 | **Scene 뷰** | 장면 편집. 위쪽 뷰포트 도구줄에 보기 모드·스냅·카메라 속도. Game 탭은 게임 카메라 화면 |
| 6 | **Details** | 고른 물체의 컴포넌트와 값. **+ 컴포넌트 추가**, 프리팹 만들기, 물리 추가 |
| 7 | **아래 패널** | 문제 · Project · Console · 실행 기록 · 문장으로 보기 · Build Log · Profiler · History · Sequencer · 실행 중 상태 · AI |
| 8 | **상태 줄** | 빌드 상태, 프레임 시간, **버그 제보 (Ctrl+Shift+B)** |

<img src="../images/editor-tour.jpg" width="100%" alt="번호 1~8이 붙은 에디터 화면">

## 2. 단축키 방식 고르기

처음 켜면 오른쪽 아래에 단축키 방식을 묻는 창이 뜹니다. **Unity 방식**(기본)과 **Unreal 방식** 중 고르고, 나중에 **Project Settings > Shortcuts**에서 바꿀 수 있습니다.
두 방식 모두 W 이동 · E 회전 · R 크기, F 포커스, F2 이름 바꾸기, Ctrl+Z/Ctrl+Y, Ctrl+S 저장입니다. 복제는 Unity Ctrl+D, Unreal Ctrl+W.

<img src="../images/shortcut-banner.jpg" width="420" alt="단축키를 어떤 방식으로 쓸까요? Unity 방식 / Unreal 방식">

## 3. 명령 팔레트와 단축키 목록

**Ctrl+K**(또는 **Edit > 명령 팔레트…**)로 명령·메뉴·물체 종류·패널·작업 공간·장면 물체·에셋을 한곳에서 찾습니다. 단어를 치면 좁혀지고, 위아래 화살표와 Enter로 고릅니다. **Ctrl+Shift+K**는 명령만.
단축키 전체는 **?**(Shift+/) 또는 **Help > 단축키 목록**. 상태 줄 오른쪽에도 `Ctrl+K 명령 팔레트 · ? 단축키`가 적혀 있습니다.

<img src="../images/editor-main.jpg" width="100%" alt="에디터 전체 화면: 상태 줄 오른쪽에 명령 팔레트와 단축키 안내">

## 4. 버그 제보

**Ctrl+Shift+B**, 상태 줄의 **버그 제보**, 또는 **Help > 버그 제보**. 스크린샷·로그·시스템 정보가 `BugReports/<날짜-시간>/`에 모이고 GitHub 이슈 양식이 열립니다. 자동으로 올라가는 것은 없습니다.

<img src="../images/console.jpg" width="100%" alt="Console 탭: 로그 줄과 정보·경고·오류 필터">

## 더 알아보기

[에디터 UI 설계](../features/editor-ui.md) · [에디터 디자인 시스템](../../design-system/project/README.md)

---

[← 문서 처음](../README.md) · [이전: 설치와 첫 프로젝트](01-install.md) · [다음: 첫 게임 만들기](03-first-game.md)
