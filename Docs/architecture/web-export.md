# 웹 내보내기 (Emscripten / WebGL2)

목표: `bdg build --platform web`이 브라우저에서 도는 폴더를 만든다. 순서와 이유는 허브 결정: 브라우저에서 바로 확인하고(데스크톱 GLES 시험 경로는 만들지 않음), 눈에 보이는 단계마다 커밋 하나.

## 도구
- **Emscripten SDK 7.0.5** (`C:\GameProjects\emsdk`, 자체 Node 24 · Python 3.13). `emcc.exe` · `emcmake.exe`가 `upstream\emscripten`에 있고, 셸마다 `emsdk_env.bat`을 부른다. 저장소 밖에 두고 커밋하지 않는다.
- 빌드: `tools/web/build.ps1` (`EMSDK` 환경변수 또는 위 기본 위치에서 SDK를 찾고, 없으면 받는 방법을 알려 주고 멈춤). 생성기는 Ninja 1.13.2(`pip install ninja`; `NINJA_EXE` 또는 PATH 또는 Python Scripts 폴더에서 찾아 `CMAKE_MAKE_PROGRAM`으로 넘김, `-Generator`로 바꿀 수 있음). `Web/`은 별도 CMake 프로젝트라 라이브러리(SDL3 …)가 `build-web/`에 한 번 만들어져 남는다.
- 시험: `tools/web/serve.ps1`로 로컬 서버를 열고 `http://localhost:8000/bidulgi_web.html`(주소는 `localhost`로: 서버가 IPv6에만 묶일 수 있어 `127.0.0.1`은 거부될 수 있음). 자동 화면 확인은 `tools/web/shot.ps1 -Name 이름`(헤드리스 Chrome + SwiftShader, 콘솔 로그 출력, `shots/web/`에 PNG). 브라우저 콘솔이 GL 오류를 바로 보여 줘서 데스크톱 ES 경로 없이 이쪽으로 시험한다.

## 단계 (각 단계 = 실제 브라우저 화면 + 커밋 하나, 데스크톱은 그대로)
- [x] (a) SDL3 창 + WebGL2(GLES 3.0) 컨텍스트가 매 프레임 화면을 지움 — `Web/main_web.cpp`. 헤드리스 Chrome에서 `OpenGL ES 3.0 (WebGL 2.0)` 확인.
- [x] (b) 엔진의 `RHI_GL.cpp`가 `BDG_GLES`로 ES 3.0/WebGL2용으로 컴파일되고(`RHI/GlEsCompat.h`: DSA 호출을 바인드·편집·복원으로 흉내, 인스턴싱은 `firstInstance*stride` 바이트 오프셋, 컴퓨트·타임스탬프·큐브맵 배열·`glCopyImageSubData`·`glGetTextureImage`는 없음/꺼짐), GLSL 450 셰이더가 `RHI::CreatePipeline` 안에서 `GlslEs`로 번역돼 조명 입방체 한 개를 그린다. 헤드리스 Chrome에서 WebGL 오류 없이 세 면이 서로 다른 밝기로 보임.
  - 아직: 저장 버퍼 → 데이터 텍스처의 호스트 쪽(CPU 사본 + 더티 범위 업로드), 렌더러 기능 끄기(컴퓨트 전용 기능), Renderer3D 전체 컴파일. (c)~(e)에서 엔진 소스가 늘면서 붙는다.
  - WebGL2는 버퍼의 종류를 처음 바인드할 때 고정한다: 인덱스 버퍼를 다른 대상에 바인드하면 오류라서 `CreateBuffer`가 용도별 대상을 기록한다.
  - 브라우저 쪽 `EndFrame`은 대기하지 않는다(WebGL2에는 블로킹 펜스 대기가 없고 프레임 페이싱은 브라우저가 한다).
- [x] (c) 묶은 게임 파일(`Content/game.bpak`, basic3d)을 가상 파일 시스템에 넣고 **엔진 전체 플레이어**(`bidulgi_player`, 메인 `CMakeLists.txt`가 Emscripten을 알아봄)가 브라우저에서 풀고, 프로젝트를 열고, 3D 렌더러로 장면(하늘·바닥·격자)을 그린다. 데스크톱 `BidulgiPlayer`와 같은 장면. wasm 10 MB(Asyncify 포함), 빌드 `tools/web/build.ps1 -Source . -Build build-web-engine -Target bidulgi_player -Pak <game.bpak>`.
  - 이식한 것: `Platform/WebCompat.h`(강제 포함, `_wfopen` 등), `Platform/WebStubs.cpp`(Guard·Crash·Watchdog·NativeModules 대역), AssetDatabase(비 Windows 스캔·감시 없음), `Window.cpp`(ES 3.0 컨텍스트, 프레임은 `requestAnimationFrame`을 기다림 = 60 fps 페이싱, `SleepPrecise`는 `emscripten_sleep`). Box2D는 자체 CMake의 오타 때문에 소스에서 직접 빌드. 웹에서 뺀 소스: Cli, LiveLink, PackagesPanel, NativeModule/Build, Accessibility_Win, ProjectPanel, Engine.cpp(편집기), Thumbnails, EngineVersions, Build.cpp.
  - 번역기(`GlslEs`): 큐브맵 배열 샘플러 제거(읽기 = 0), 꺼 둔 저장 배열(`uVolSH`, `uVolVis` = 조명 프로브 볼륨)은 0, `uint` 인덱스 오버로드, 프래그먼트 입력·버텍스 출력의 `layout(location)` 제거. RHI는 저장 버퍼마다 CPU 사본 + RGBA32UI 데이터 텍스처(바뀐 줄만 올림)를 두고 높은 텍스처 유닛부터 배정한다(포워드 셰이더는 15유닛).
  - 컴퓨트가 없는 것: 볼류메트릭 포그는 꺼진다(`RHI::SupportsCompute()`), GPU 스키닝·GPU 파티클은 각자의 CPU 경로를 쓴다.
  - 도구: `BDG_DUMP_ES=<폴더> bdg shot …`이 번역된 셰이더를 덤프하고 `tools/web/escheck.ps1`이 브라우저 WebGL2로 전부 컴파일해 오류 줄을 보여 준다(링크 13분을 기다리지 않는 빠른 루프; 서버는 `python -m http.server`를 따로 띄우고 주소는 `[::1]`).
  - 아직: 글꼴(Fonts/*.otf 안 들어감), 오디오(사용자 클릭 뒤에 시작해야 함), 기본 쉘 대신 전용 페이지(h).
- [x] (d) 입력 · UI · 글꼴
- [x] (e) Lua · Graph
- [x] (f) Jolt
- [ ] (g) 오디오
- [ ] (h) `bdg build --platform web`, 페이지(진행 막대, 클릭해서 시작), 로컬 서버 명령

C#·네이티브 C++ 모듈은 웹에서 돌 수 없다: (h)에서 `bdg build`가 해당 스크립트를 이름으로 말하고 멈춘다.

### (d) 글꼴·화면 채우기·그림 비교 (확인된 것)
- 글꼴: `Assets/Fonts/Pretendard-Regular.otf`를 `/Fonts/`로 미리 실어 보낸다(Player.cpp가 exe 옆 `Fonts/`를 찾음). 로그: `font: /Fonts/Pretendard-Regular.otf (… SDF atlas 2048x2048)`.
- 하늘 반사광: 큐브맵 배열은 ES 3.0에 없어 **큐브 하나(하늘 프로브 = 0번 층)**로 대신한다. 다른 프로브 층은 1×1 쓰레기 텍스처에 그려지고 검게 읽힌다. 큐브 면 읽기(`ReadTextureLevel`)는 프레임버퍼 + `glReadPixels`로 한다(하늘 SH 계산용).
- **텍스처 유닛 16개**: 실제 GPU(WebGL2 최소 보장)는 프래그먼트 셰이더 유닛이 16개다. 소프트웨어 렌더러(SwiftShader)는 32개라 문제를 가린다. `forward3d`는 17개였으므로 웹에서 `uHeightMap`(시차), `uGeoSSR`·`uPrevColor`(SSR)를 끈다(읽기 = 0). `tools/web/escheck.ps1`가 16개 초과를 실패로 잡는다.
- 화면: `tools/web/shell.html`이 창을 가득 채운다. `Window::Present()`가 캔버스 CSS 크기가 바뀔 때만 SDL 창 크기를 맞춘다(크기를 바꾸면 캔버스가 지워지므로 매 프레임 하지 않음). SDL 3.2.10에는 fill-document 속성이 없다.
- 그림 비교: 페이지에 `?shot=<url>&at=<ms>`를 주면 그 시간에 캔버스를 PNG로 `<url>`에 POST한다(`tools/web/recv.py <포트> <폴더>`가 받는다). `tools/web/compare.py 데스크톱.png 웹.png`가 같은 크기로 줄여 평균 차이(%)와 바닥 색을 낸다. 물체·그림자·격자 질감이 있는 장면(basic3d + 큐브 2개 + 공)에서 **평균 차이 0.73 %**, 바닥 (169,179,198) 대 (169,180,198).
- 헤드리스 Chrome의 `--screenshot`은 캔버스를 검게 찍는다(WebGL 캔버스 합성 시점 문제). 위의 `?shot=`를 쓴다.

### (e) Lua·Graph (확인된 것)
- Lua 스크립트(회전 큐브, `Input.Down("Jump")`, HUD 텍스트 = 프레임 카운터)와 Graph 스크립트(`Event.Update` → `Set`, `Transform.Set position`, 공이 사인으로 움직임)가 브라우저에서 데스크톱과 같게 돈다. 하늘 대기(`Sky.atmosphere`)와 구름 패스도 그려진다(셰이더 86개 전부 컴파일, 16유닛 이내).
- **60 fps**: 이 PC의 NVIDIA RTX 5070 Ti 위에서 프레임당 ~16 ms(엔진 CPU 시간 합 ~2 ms), 초당 59~60 프레임. 로그 `web frame: input … play … render … ui … present …`(300프레임마다)와 페이지 `?fps`로 잰다.
- **주의(측정 환경)**: 헤드리스 Chrome의 기본값과 앱 브라우저 창은 **WARP(소프트웨어 D3D11)**를 골라 15 fps로 나온다. 실제 GPU를 쓰려면 `--use-angle=gl --use-gl=angle --ignore-gpu-blocklist --disable-gpu-sandbox --in-process-gpu`(이 경우 텍스처 유닛은 32개로 보고되므로 16유닛 점검은 `escheck`가 한다).
- 화면 비교(구름·Lua·Graph 장면, 서로 다른 시각이라 물체 위치가 다름): 평균 차이 2.9 %, 바닥 (181,187,200) 대 (182,188,201).

### (f) Jolt (확인된 것)
- Jolt는 브라우저에서 그대로 돈다(스레드 없이 단일 스레드 작업 시스템). Rigidbody + 자동 Collider인 큐브가 y=4에서 떨어져 땅에 멈추고, Lua HUD의 높이 값이 데스크톱과 같다(둘 다 `y -0.00`, 180 걸음 뒤). 로그: `physics: jolt 2 bodies … 2 auto colliders`. Box2D도 같은 방식으로 소스에서 빌드되어 들어 있다(2D 장면은 아직 따로 확인하지 않음).
