# 10. AI와 bdg CLI·MCP

[← 문서 처음](../README.md) · [이전: 패키지](09-packages.md)

에디터 UI·`bdg` 명령줄·AI 에이전트가 **같은 명령 버스**로 장면을 고칩니다. 그래서 AI가 한 일도 Ctrl+Z 한 번으로 되돌리고, 적용 전에 미리 볼 수 있습니다.

## 1. 같은 명령 버스

누가 고치든 명령이 되어 명령 버스를 지나 장면(JSONL)을 바꿉니다. 하나의 Undo, `--dry-run`, 모든 명령 `--json`.

<img src="../../docs-media/svg/how-it-works.svg" width="100%" alt="UI·CLI·AI → 명령 버스 → JSONL 장면">

## 2. bdg로 읽고 고치기

프로젝트 폴더에서(또는 `--project <dir>`):

```powershell
bdg outline                                   # 물체 트리
bdg query Player --json                       # 찾기
bdg set player pos=0,2,0 --dry-run --json     # 적용 전 diff
bdg set player pos=0,2,0                      # 적용
bdg validate                                  # 검사
bdg shot --quality 높음                        # 사진 → .cache/shots/Main.png
bdg build --check                             # 빌드 사전 검사
```

<img src="../../docs-media/svg/cli-demo.svg" width="100%" alt="bdg new, query --json, set --dry-run --json, shot을 실행하는 터미널">

## 3. AI 에이전트에 MCP 서버 연결

Claude Code는 프로젝트의 `.mcp.json`, Claude Desktop은 `claude_desktop_config.json`에:

```json
{
  "mcpServers": {
    "bidulgi": { "command": "bdg", "args": ["mcp", "--project", "C:/Games/MyGame"] }
  }
}
```

`bdg`가 PATH에 없으면 `bdg.exe`의 전체 경로를 씁니다. Claude Code는 `claude mcp add bidulgi -- bdg mcp --project C:/Games/MyGame`로도 됩니다.
도구: `scene_view`, `scene_outline`, `query`, `schema`, `set`, `add`, `del`, `addcomp`/`rmcomp`, `validate`, `shot`, `run_check`, `build`, `read_log`, `list_docs`/`read_doc`. 고치는 도구는 모두 `dry_run`을 받고, 호출 한 번이 Ctrl+Z 한 번입니다.

<img src="../../docs-media/svg/how-it-works.svg" width="100%" alt="AI 에이전트가 MCP로 명령 버스를 씁니다">

## 4. 에디터가 열려 있을 때

에디터가 그 프로젝트를 열고 있으면 장면 도구는 에디터의 명령 버스로 갑니다. 고친 내용이 에디터에 바로 보이고 제목에 ●가 붙습니다(저장은 사람이). 플레이 중에는 거절됩니다("Stop한 뒤 다시").

<img src="../images/editor.jpg" width="100%" alt="에디터: 제목 줄의 MyGame · Main.scene">

## 5. AI에게 프로젝트 알려 주기

`bdg new`로 만든 프로젝트에는 `AGENTS.md`가 있습니다: 파일 지도, "요청 → 바꿀 것" 표(예: "총을 샷건으로" → `Weapon.weapon = "shotgun"`), 규칙, 확인 순서(`bdg build --check` → `bdg build`). 엔진 전체 레퍼런스는 [`Docs/llms.txt`](../llms.txt)(MCP 리소스 `bidulgi://docs/llms.txt`).

<img src="../images/editor.jpg" width="100%" alt="Project 패널에 보이는 AGENTS.md">

## 더 알아보기

[MCP 서버](../features/mcp.md) · [AI 에이전트 연동](../features/agent-integration.md) · [명령 버스와 리플렉션](../architecture/command-bus-and-reflection.md)

---

[← 문서 처음](../README.md) · [이전: 패키지](09-packages.md)
