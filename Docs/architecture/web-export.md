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
- [x] (g) 오디오
- [x] (h) `bdg build --platform web`, 페이지(진행 막대, 클릭해서 시작), 로컬 서버 명령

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

### (g) 소리
- 소리는 miniaudio의 웹 백엔드(Web Audio)로 나간다. 브라우저는 클릭 전에는 소리를 막으므로 페이지의 **「눌러서 시작」 버튼**을 누른 뒤에 엔진이 시작된다(오디오 장치는 그 뒤에 만들어져서 바로 소리가 난다). 헤드리스 검사에서는 `?autostart`로 이 클릭을 건너뛴다. 실제 귀로 듣는 확인은 사람이 해 봐야 한다.

### (h) `bdg build --platform web` 과 `bdg serve`
```
bdg build --platform web [--web-player <폴더>] [--out <폴더>] [--config …]   # 출력: Builds/Web-<config>/
bdg serve Builds/Web-Development [--port 8080]                                # http://localhost:8080/ (127.0.0.1만)
```
- 출력 폴더: `index.html`(제목·저장 칸 이름이 채워진 페이지: 진행 막대, 「눌러서 시작」, 창을 가득 채움), `game.bpak`, `bidulgi_player.js/.wasm/.data`, `THIRD-PARTY-NOTICES.txt`, `build-report.txt`. 게임 빌드 자체는 컴파일러가 필요 없다(미리 빌드한 웹 플레이어를 복사하고 pak만 새로 묶음, 몇 초).
- 웹 플레이어는 `tools/web/build.ps1 -Source . -Target bidulgi_player`로 한 번 빌드한다(Emscripten **7.0.5**; `EMSDK` 환경 변수에 emsdk 폴더. 없으면 emsdk를 받아 `emsdk install 7.0.5 && emsdk activate 7.0.5`). 결과 폴더를 `bdg.exe` 옆 `WebPlayer/`로 두거나 `--web-player`/`BDG_WEB_PLAYER`로 알려 준다. 없으면 `bdg build`가 받는 법을 적고 멈춘다.
- **C# 스크립트와 C++ 모듈은 브라우저에서 돌지 않는다**: 검사가 파일 이름을 대며 오류로 멈춘다(Lua·Graph로 다시 쓰거나 Windows 빌드를 쓰라고 안내). 깨진 게임을 만들지 않는다.
- **저장**: 페이지가 IndexedDB(IDBFS)를 `/idb/<회사-게임이름>`에 붙이고 `BDG_SAVE_DIR`/`BDG_SETTINGS_DIR`로 알려 준다(2초마다·탭을 숨기거나 닫을 때 기록). 같은 주소의 다른 게임과 섞이지 않는다.
- 확인(Jolt 장면, 이 PC 실제 GPU, 헤드리스 Chrome): 빌드한 폴더를 `bdg serve`로 열어 `?autostart`로 시작, 바탕 데스크톱 그림과 평균 차이 1.76 %. 크기: wasm 10.2 MB, data 1.6 MB, 게임 pak 1 KB(템플릿 장면).
- 시험: `Tests/WebBuildTests.cpp`(C#/C++/플레이어 없음 오류, 서버의 경로 규칙: `..`·`%2e`·드라이브 문자·역슬래시 거부).
- CI: 새 제3자 액션 없이는 Emscripten을 받을 수 없어 추가하지 않았다(허락이 필요한 일이라 허브에 알림).

### (h2) 웹 플레이어 위치, 오류 순서, 브라우저 검사
- **웹 플레이어는 한 곳에서**: `tools/web/build.ps1 -Source . -Target bidulgi_player -Build build-web-player`가 끝나면 스스로 `Bin/WebPlayer/`(그리고 데스크톱 빌드가 있으면 `build/Release/WebPlayer/`)에 4개 파일을 복사한다. `bdg build --platform web`은 `bdg.exe` 옆 `WebPlayer/`를 본다. **엔진을 묶어 배포할 때는 `Bin/` 안의 `WebPlayer/`를 함께 넣는다**(배포 묶음은 이 저장소 밖). 빌드 폴더는 `build-web-player` 하나만 쓴다. 페이지(`shell.html`)를 고치면 다시 링크된다.
- **C#/C++ 먼저**: 웹 빌드는 C# 스크립트·C++ 모듈을 먼저 찾아 한 줄(파일 이름 포함)로 멈춘다. 장면 검사의 "컴포넌트를 아는 코드가 없음" 같은 줄은 나오지 않는다.
- **입력·소리·저장·2D 검사**: `tools/web/check.ps1`(실제 GPU Chrome을 DevTools 프로토콜로 조종, `tools/web/check.py`, 내려받는 것 없음)이 `bdg build --platform web`으로 검사용 게임 둘(`tools/web/check/3d`, `2d`)을 만들어 `bdg serve`로 열고 한 줄을 낸다:
  - 키 누름/뗌(D 누르면 이동, 떼면 멈춤), 창이 포커스를 잃으면(blur) 누른 키가 풀림, Space로 점프 + 저장, Space/↓가 페이지를 스크롤하지 않음(기본 동작 막힘), 마우스 클릭과 터치(= 마우스 클릭으로 들어옴)가 Lua에 닿음.
  - **소리**: 모든 오디오 노드의 출력을 AnalyserNode로 따서 잰다. 클릭 전에는 오디오 컨텍스트가 0개·수준 0, 클릭 뒤 0.37(최대 진폭, 440 Hz 사인)이 나온다.
  - **저장**: Space로 `Save.Write` → 3초 뒤 페이지를 다시 불러오면 `Save.Load`가 같은 값(1)을 읽는다.
  - 2D: Rigidbody2D 상자 3개가 떨어져 쌓이는 장면(이 엔진에는 스프라이트 컴포넌트가 없고 2D 물리는 메시와 함께 쓴다)을 데스크톱 그림과 비교: 평균 차이 0.55 %.
  - 마지막 줄 예: `WEBCHECK PASS {...} 2d_diff=0.55% (limit 5%)`, 프레임은 60 fps.
- CI에는 넣지 않았다(Emscripten이 필요).

### 그림으로 된 2D 템플릿: `pixelhop`
- `bdg new <폴더> --template pixelhop --name "게임 이름"` → 타일맵 레벨(`Ground`), 스프라이트 시트 비둘기(`SpriteAnimator` 클립: 대기·달리기·점프·낙하), 도는 동전, 구름, 터치 버튼(`UI.Button(...).down` / `.clicked`)이 있는 Lua 게임 한 파일(`Assets/Game/Hero.lua`). 그림은 `tools/gen_pixelhop.py`가 코드로 그린다(다운로드·복사 없음, 같은 파일이 매번 나옴).
- 시험: 에디터에서 `BDG_PIXELHOP_TEST`(키 D·Space·A를 넣어 플레이: 동전·점프·시트 칸·동전 회전·뒤집기를 본다, 시간이나 그래픽 카드에 걸리지 않음), 빌드한 PC 게임의 마지막 그림에 잔디·흙 타일이 있고 스프라이트 이미지가 빠지지 않았는지(`tools/ci/groups/game.ps1`), 웹은 `tools/web/check.ps1 -Game pixelhop [-Shot 그림.png]`(브라우저 그림을 빌드한 PC 게임의 그림과 2 % 안에서 비교, 키보드와 터치, 프레임 수).

### 웹으로 나가는 게임 템플릿: `webrunner`
- `bdg new <폴더> --template webrunner --name "게임 이름"` → Lua 한 파일(`Assets/Game/Runner.lua`)로 된 작은 게임(달리기·점프·동전·저장되는 최고 점수·떨어지면 다시 시작, 키보드 + 터치 버튼). 도형과 템플릿 재질 3개, 만든 소리(Jump/Coin)뿐. `bdg build`(Windows)와 `bdg build --platform web`이 아무것도 안 고치고 둘 다 된다.
- 시험해 보기: `tools/web/check.ps1 -Game webrunner [-Shot 그림.png]` — 템플릿을 만들고, 웹으로 빌드해 `bdg serve`로 열고, 실제 GPU Chrome에서 키(D 달리기→동전 2개→점수·최고 저장), Space 점프, 터치 점프 버튼, 떨어져서 다시 시작, 새로고침 뒤 저장된 최고 점수를 확인한다(`WEBCHECK RUNNER PASS …`, 60 fps).
- Lua 버튼: `UI.Button(이름).clicked`는 클릭 한 번에 한 번 true(읽으면 클릭을 가져간다, C#과 같다)이고 `.down`(= `.held`)은 누르고 있는 동안 true다. 장면의 `"onClick":"Hero:OnLeft"`로 물체의 Lua 함수에 잇는 방법도 그대로 된다. 터치 버튼은 `.down`으로 "누르는 동안만 달림"을 만들 수 있다.

