# bdg 명령줄

에디터와 같은 명령 버스로 장면을 읽고 바꿉니다(실행 취소 기록에 남음). 모든 명령에 `--json`을 붙이면
결과와 오류가 JSON 한 개로 나옵니다: `{"ok", "exit", "command", "output": [...], "error": {"code", "message", "hint"}}`.

```
bdg — 비둘기 엔진 명령줄 (에디터와 같은 명령 버스)
  new <dir> [--template basic3d|empty|fps|platformer2d|thirdperson|arena|webrunner|pixelhop] [--name 게임 이름] [--multiplayer]   (fps, platformer2d, thirdperson, arena, webrunner, pixelhop = 바로 할 수 있는 게임 템플릿; webrunner는 Lua라서 웹으로도 나감; arena = 멀티플레이; --multiplayer = 기본 장면에 멀티플레이 기본)
  view [scene] | outline [scene] | query <pattern> [-f pos,Health.hp] | schema [Type]
  set <target> path=value ... [--dry-run] | add <id> [--name N] [--parent P] [--pos x,y,z] [--comp Type]
  del <id>... | addcomp <id> <Type> | rmcomp <id> <Type>
  doctor [scene] [--all]   (프로젝트 상태 점검: 깨진 참조, 에셋 규칙, 안 쓰는 에셋을 한 화면에; --all: 모든 줄)
  validate [scene | 파일.graph [--fix]] | refs <asset> | unused   (--fix: 깨진 연결·겹친 id·순환 "after"를 고치고 원본은 .bak으로 남김)
  csharp-bindings [file]  (C# 클래스 생성)
  table import <csv> [out] | export <table.jsonl> [out] | check <file>  (데이터 테이블)
  pkg add <폴더|.bdgpkg|git URL#태그|이름@범위> | remove | update | install | list | embed | why | pack  (패키지, --offline)
  engine list | add <폴더> [--version 1.2.3] | remove <버전> | which [프로젝트] | install --from-project [프로젝트]   (엔진 버전 여러 개: 로컬만, 내려받기는 서버가 필요해 아직 없음)
  open [폴더 | 파일.bdgproject] [--dry-run] [--force]   (프로젝트가 기록한 엔진 버전으로 편집기를 엶)
  sdk <폴더>                       게임 C++ 모듈 SDK (헤더, CMakeLists.txt, 예제)
  native build [--clean]           Native/의 C++ 모듈을 에디터처럼 빌드 (걸린 시간)
  serve <웹 빌드 폴더> [--port 8080]  (웹 빌드를 이 PC에서 열어 보는 서버, 127.0.0.1만)
  build [--check] [--out <dir>] [--config Debug|Development|Shipping] [--zip] [--scripts a.dll;b.dll] [--platform windows|web] [--web-player <dir>]  (게임 빌드; web: 브라우저용 폴더)
  vfx view <이펙트 이름 | 파일.vfx>   (파티클 모듈 스택을 단계별로 보기)
  nodes [filter] | call <target> <Component.Function | Component.Get x | Component.Set x> [인자...]
  check <BDG_..._TEST> [--frames N] [--env 이름=값]...  (에디터 자동 검사 하나, 결과 줄 출력)
  mcp [--project <dir>]  (MCP 서버: AI 에이전트가 stdio로 붙음 — Docs/features/mcp.md)
  shot [scene] [--bookmarks] [--camera yaw,pitch,dist[,x,y,z]] [--quality 최소|낮음|보통|높음|최고] [--out <dir>] [--frames N]  (장면 사진, 파일 경로 출력)
공통: --project <dir> --scene <이름 또는 경로> --json (결과·오류를 JSON 한 개로)
```
