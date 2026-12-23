# 게임 C++ 모듈 (빠른 C++ 반복, 4-6)

게임 코드를 C++로도 쓸 수 있습니다. 엔진을 다시 빌드하지 않고, **저장하면 1~2초 뒤 실행 중인 게임에 반영**됩니다.
게임 로직은 여전히 C#·Lua·Graph를 권장하고, C++은 성능이 필요한 곳이나 엔진 확장에 씁니다.

## 쓰는 법

1. **Assets › 새 C++ 모듈** (또는 명령 팔레트 `에셋 › 새 C++ 모듈`) → `<프로젝트>/Native/NewModule/NewModule.cpp`가 생깁니다.
2. 에디터가 이 폴더를 지켜봅니다. 파일을 저장하면 그 모듈만 빌드하고(엔진은 빌드하지 않음) 실행 중에 바꿔 끼웁니다.
3. Console에 결과가 나옵니다.
   - 성공: `C++ 모듈 NewModule 실행 중: 수정→실행 1.18초 (빌드 0.44초, 파일 1개 컴파일, 교체 301ms)`
   - 실패: `C++ 모듈 NewModule 빌드 실패 (오류 2개): 마지막으로 성공한 버전이 계속 실행됩니다`와 컴파일러가 낸 줄 (`Native\NewModule\NewModule.cpp(12): error C2065: ...`)

```cpp
#include <bdg/game.h>

struct SpinnerState {
  float angle = 0; // 다시 빌드해도 이어지는 값 (평범한 데이터만)
};

struct Spinner : bdg::Module<SpinnerState> {
  void OnPlay() override { state = {}; }
  void Update(double dt) override {
    state.angle += float(90 * dt);
    const std::string cube = bdg::Find("Cube");
    if (!cube.empty()) bdg::Set(cube, "Transform.rotation.y", state.angle);
  }
};

BDG_MODULE(Spinner)
```

- 폴더 하나가 모듈 하나입니다 (`Native/<이름>/` 안의 모든 `.cpp`, 하위 폴더 포함). 이름은 폴더 이름.
- `Update`는 Play 중 매 프레임 게임 시간으로 불립니다 (일시정지·배율·한 프레임 진행 반영). `OnPlay`·`OnStop`·`OnLoad`·`OnUnload`도 있습니다.
- 엔진 호출은 C#·Lua와 같은 요청 API입니다: `bdg::Find`, `bdg::Get`/`GetNumber`, `bdg::Set`/`SetJson`(되돌리기 되는 명령), `bdg::Emit`(이벤트), `bdg::Log`/`Warn`/`Error`, 그 밖은 `bdg::Request(json)`.

## 다시 빌드할 때 무엇이 남나

| | 다시 로드 후 |
|---|---|
| 장면 (오브젝트, 값, 되돌리기 기록) | 그대로 (장면은 엔진에 있음) |
| 모듈의 `State` | 이어짐. 크기가 바뀌면(필드 추가) `State{}`로 시작하고 경고 |
| Play 중인지 | 이어짐 (`OnPlay`를 다시 부르지 않음) |
| 빌드·로드 실패 | 이전 모듈이 계속 실행, 오류는 Console에 |
| 모듈이 크래시 (`Update`에서 잘못된 포인터 등) | 에디터는 계속 동작. 그 모듈만 멈추고 오류 표시, 고쳐 저장하면 다시 로드 |

`State`는 평범한 데이터여야 합니다 (`std::string`, 포인터, 가상 함수 없음: 컴파일 때 검사). 새 DLL로 바이트 그대로 옮기기 때문입니다.

## 왜 빠른가

- **엔진 라이브러리가 없습니다.** 모듈은 `bdg/bdg_module.h`(C ABI)와 `bdg/game.h`(그 위의 얇은 C++ 헤더)만 포함하고, 엔진은 로드할 때 함수 표(`bdg_host`)를 넘깁니다. 링크할 것도, 다시 빌드할 엔진 코드도 없습니다.
- **바뀐 파일만 컴파일**: `.obj`보다 새 `.cpp`, 그리고 모듈 헤더나 SDK 헤더가 바뀌면 그 모듈 전체. 여러 파일은 `cl /MP`로 함께.
- **컴파일러 환경은 한 번만**: vswhere로 찾은 `vcvars64.bat`의 환경을 `.cache/Native/msvc-env.txt`에 저장 (처음 한 번 1~1.5초).
- **교체**: DLL을 임시 사본으로 복사해 로드합니다 (빌드가 원본을 덮어쓸 수 있게). 상태 저장 → 새 DLL 로드(상태 받음) → 받아들였으면 이전 DLL 해제.

## 측정 (2026-12-23, 이 개발 PC, Release 에디터, `BDG_CPPRELOAD_TEST`)

| 작업 | 목표 | 측정 |
|---|---|---|
| `.cpp` 한 줄 수정 → 실행 중 반영 | 5초 이하 | 1.2~1.6초 |
| 헤더 수정 → 반영 | 15초 이하 | 1.1~1.6초 |
| 클린 빌드 (`bdg native build --clean`, 예제 모듈 1개) | 60초 이하 | 0.7초 (컴파일러 준비 포함 1.7초) |

수정→실행의 내역은 대략 파일 감지 0.2~0.4초 + 컴파일·링크 0.4~0.9초 + 교체 0.3초입니다. 교체 시간의 대부분은 Windows가 새 DLL을 로드할 때 하는 검사(LoadLibrary 약 0.1~0.3초)입니다. CI는 같은 검사에서 두 시간이 5초를 넘으면 실패하고, 값을 실행 페이지에 남깁니다.

## 빌드한 게임

`bdg build`(에디터의 Build 포함)가 `Native/`의 모듈을 Release로 컴파일해 게임 폴더의 `Native/<이름>.dll`과 목록 `Native/modules.txt`로 넣고, 플레이어가 시작 장면을 연 뒤 로드합니다. 플레이어는 파일을 지켜보거나 다시 로드하지 않습니다.

- 컴파일 오류는 빌드 오류입니다: `[오류] C++ · Native\Lifter\Lifter.cpp(14): error C2059: ... → 고친 뒤 다시 빌드하세요`. 컴파일은 출력 폴더를 지우기 전에 하므로 이전 빌드가 그대로 남습니다.
- 빌드하는 PC에는 MSVC가 있어야 합니다 (모듈이 없는 프로젝트는 필요 없음). 플레이어 PC에는 필요 없습니다 (Visual C++ 런타임은 엔진과 같음).
- DLL이 없거나(`C++ 모듈 Lifter이(가) 없습니다 (Native/Lifter.dll). 게임 폴더를 통째로 다시 받으세요`) 다른 엔진 버전으로 만들어졌으면(`…을(를) 불러올 수 없습니다: … 이 엔진 버전으로 게임을 다시 빌드하세요`) 플레이어가 알림 창으로 알리고 로그에 남깁니다. 나머지 게임은 계속 실행됩니다.

## 명령줄

```
bdg sdk <폴더>                  SDK 내보내기: include/bdg/{bdg_module.h,game.h}, IDE용 CMakeLists.txt, 예제 모듈
bdg native build [--clean]      프로젝트의 Native/ 모듈을 에디터와 같은 방식으로 빌드 (걸린 시간 표시)
```

- `BDG_SDK`: SDK 폴더 (없으면 실행 파일 옆 `sdk/`, 그다음 소스 트리의 `Engine/include`).
- `BDG_VCVARS`: 쓸 `vcvars64.bat` (vswhere 대신).
- `BDG_CPP_LAUNCHER`: 각 `cl.exe` 앞에 붙일 프로그램 (예: `sccache`). 이때는 파일마다 따로 컴파일합니다.

## 아직 없는 것

- Windows + MSVC만 (Visual Studio의 "C++ 데스크톱 개발" 필요). clang-cl·Linux는 다음 단계.
- 디버그 정보(PDB)를 만들지 않습니다: 모듈 안에 중단점을 걸 수 없습니다.
- 헤더 도구(리플렉션) 증분 처리, 미리 컴파일된 헤더·유니티 빌드 자동 설정: `game.h`가 작아 지금은 이득이 없어 보류. 모듈이 커지면 다시 측정합니다.
- 모듈이 새 컴포넌트 타입을 등록하는 기능은 없습니다 (요청 API로 기존 컴포넌트를 읽고 씀).
