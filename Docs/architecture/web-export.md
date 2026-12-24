# 웹 내보내기 (Emscripten / WebGL2)

목표: `bdg build --platform web`이 브라우저에서 도는 폴더를 만든다. 순서와 이유는 허브 결정: 브라우저에서 바로 확인하고(데스크톱 GLES 시험 경로는 만들지 않음), 눈에 보이는 단계마다 커밋 하나.

## 도구
- **Emscripten SDK 7.0.5** (`C:\GameProjects\emsdk`, 자체 Node 24 · Python 3.13). `emcc.exe` · `emcmake.exe`가 `upstream\emscripten`에 있고, 셸마다 `emsdk_env.bat`을 부른다. 저장소 밖에 두고 커밋하지 않는다.
- 빌드: `tools/web/build.ps1` (`EMSDK` 환경변수 또는 위 기본 위치에서 SDK를 찾고, 없으면 받는 방법을 알려 주고 멈춤). 생성기는 매개변수(`-Generator`, 기본 `NMake Makefiles`; Ninja가 생기면 `-Generator Ninja`). `Web/`은 별도 CMake 프로젝트라 라이브러리(SDL3 …)가 `build-web/`에 한 번 만들어져 남는다.
- 시험: `tools/web/serve.ps1`로 로컬 서버를 열고 `http://localhost:8000/bidulgi_web.html`. 자동 화면 확인은 헤드리스 Chrome(`--headless=new --use-angle=swiftshader --enable-unsafe-swiftshader --virtual-time-budget=8000 --screenshot=…`, 콘솔은 `--enable-logging=stderr`).

## 단계 (각 단계 = 실제 브라우저 화면 + 커밋 하나, 데스크톱은 그대로)
- [x] (a) SDL3 창 + WebGL2(GLES 3.0) 컨텍스트가 매 프레임 화면을 지움 — `Web/main_web.cpp`. 헤드리스 Chrome에서 `OpenGL ES 3.0 (WebGL 2.0)` 확인.
- [ ] (b) 번역한 셰이더(`RHI/GlslEs`)로 조명 입방체 한 개
- [ ] (c) 묶은 게임 파일에서 장면 읽기
- [ ] (d) 입력 · UI · 글꼴
- [ ] (e) Lua · Graph
- [ ] (f) Jolt
- [ ] (g) 오디오
- [ ] (h) `bdg build --platform web`, 페이지(진행 막대, 클릭해서 시작), 로컬 서버 명령

C#·네이티브 C++ 모듈은 웹에서 돌 수 없다: (h)에서 `bdg build`가 해당 스크립트를 이름으로 말하고 멈춘다.
