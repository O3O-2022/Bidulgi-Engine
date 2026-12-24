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
- [ ] (c) 묶은 게임 파일에서 장면 읽기
- [ ] (d) 입력 · UI · 글꼴
- [ ] (e) Lua · Graph
- [ ] (f) Jolt
- [ ] (g) 오디오
- [ ] (h) `bdg build --platform web`, 페이지(진행 막대, 클릭해서 시작), 로컬 서버 명령

C#·네이티브 C++ 모듈은 웹에서 돌 수 없다: (h)에서 `bdg build`가 해당 스크립트를 이름으로 말하고 멈춘다.
