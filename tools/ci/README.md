# CI 검사 묶음 (tools/ci)

예전에는 `ci.yml` 안에 1400줄짜리 스크립트 하나가 있었고 Windows 작업이 60~75분 걸렸습니다.
지금은 이렇게 나뉩니다.

```
build (Debug)  ─┐
build (Release)─┴─> smoke core / ui / project / game / unit / perf  (병렬)
                          └─> "Windows (MSVC)"  (이름을 지키는 마무리 작업)
```

- **build**: Debug와 Release를 따로 병렬로 빌드해 (경고 0개 검사 포함) 결과물을 올립니다. Mesa 소프트웨어 OpenGL DLL도 같이.
- **smoke**: 결과물을 받아 `tools/ci/run.ps1 -Group <이름>`을 돌립니다. 한 그룹이 실패해도 다른 그룹은 끝까지 갑니다.
- 그룹 파일은 `tools/ci/groups/<이름>.ps1`, 공용 부분(`Invoke-Editor`, `$errors`)은 `tools/ci/common.ps1`.
  옛 스크립트를 문장 경계에서 잘라 옮겼습니다. `$errors +=` 228줄이 그대로 있는지 옮길 때 대조했습니다.
- 새 검사는 **같은 분야 검사 옆**에 그 그룹 파일에 넣습니다.

| 그룹 | 내용 |
|---|---|
| core | 시작 화면, 도킹, 명령 버스, 크래시 보고, 씬 파일, 인스펙터, 그래프·Lua 편집기, UI 디자이너 |
| ui | UI 검토 화면들, 서랍·프로젝트 패널, AI 패널, 플레이 패널, 게임 기본, 그레이박스, 지형·식생 |
| project | 에셋 도구, 하이어라키·인스펙터 세부, `bdg` 명령줄, C# 디버깅, 멀티플레이 |
| game | 패키지, 프리팹, 애니메이션, 시퀀서, 네이티브 모듈, 저장, 조명, 이미지 회귀 |
| unit | 단위 테스트 전체, 그래프 속도 기록, **디자인 일치 검사**(`tools/ui_compare/compare.py`) |
| perf | **성능 회귀 검사** (아래) |

## 내 PC에서 돌리기

```powershell
tools/ci/run.ps1 -Group core      # 예: 한 그룹 (core, ui, project, game, unit, perf)
tools/ci/run.ps1 -Group all       # 전부 차례로
```

`build/Release`와 `build/Debug`가 먼저 빌드되어 있어야 합니다. CI의 창은 드로어블 1280x720(표시 배율 1)입니다.
배율이 다른 PC에서는 스크립트가 그 드로어블이 되는 창 크기(UI 단위)를 `BDG_WINDOW_SIZE`로 넘깁니다
(배율 150 %면 853x480). 그래서 좁은 화면에서 실패하는 것은 CI에서도 실패합니다. `-Size WxH`로 바꿀 수 있고,
`-Software`는 Mesa 소프트웨어 GL, `-KeepFiles`는 끝난 뒤 `Bidulgi.log`·`BugReports/`·`ci-*`를 지우지 않습니다.

## 성능 회귀 (perf 그룹)

고정 장면(`Tests/RenderReference`, 3번 실행의 중앙값)에서 시작 시간, 프레임 시간, 메모리, 그래프 속도 4개를 재서
`tools/ci/perf-baseline.json`과 비교합니다. 호스트 러너는 흔들리므로 **1.5배면 경고, 2배 이상이면 실패**입니다.
기준값이 비어 있으면 숫자만 보여 주고 안내를 냅니다: 첫 CI 실행의 `perf` 결과물(`perf-result.json`)을
`perf-baseline.json`으로 복사해 커밋하면 비교가 시작됩니다. 로컬 실행은 기준값(러너 값)과 비교하지 않습니다 (`-Compare`로 켬).
