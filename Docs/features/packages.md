# 패키지 시스템

> **한눈에 보기** — 에셋·스크립트·프리팹을 프로젝트끼리 나눠 쓰는 단위입니다. **Package Manager** 탭이나 `bdg pkg`로 추가하고, 패키지는 읽기 전용 층으로 올라갑니다(같은 경로는 위 층이 이김).
>
> 따라 하기: [패키지 안내서](../guide/09-packages.md)

<img src="../images/packages.jpg" width="100%" alt="Package Manager 탭">

<img src="../../docs-media/svg/packages-layers.svg" width="100%" alt="패키지 층: 위 층의 파일이 이깁니다">


작성 2026-12-11 (1.0, 레인 C). 설계 배경은 [libraries-and-packaging §3](../architecture/libraries-and-packaging.md#3-패키지-시스템-엔진-확장과-공유).

에셋, C#·Lua·Graph 스크립트, 프리팹, 템플릿, 에디터 확장을 프로젝트끼리 나눠 쓰는 단위입니다. 유니티 Package Manager처럼 쓰지만, 파일은 모두 텍스트이고 git으로 공유합니다.

## 1. 패키지 하나

폴더 하나에 `bdgpkg.json`이 있으면 패키지입니다.

```json
{
  "name": "com.studio.props",
  "version": "1.2.0",
  "description": "상자·통·램프 프리팹",
  "engine": ">=0.0.1 <2.0",
  "dependencies": { "com.bdg.tween": "^1.0.0" },
  "license": "MIT"
}
```

| 필드 | 뜻 |
|---|---|
| `name` | 소문자·숫자·`.`·`-`·`_` (예: `com.studio.props`) |
| `version` | semver (`1.2.0`, `1.0.0-beta.2`) |
| `engine` | 이 패키지가 도는 엔진 버전 범위. 맞지 않으면 설치를 거절합니다 |
| `dependencies` | 다른 패키지와 출처(범위, 폴더, git) |
| `license` | 설치할 때 Package Manager의 툴팁에 보여 줍니다 |

`.`으로 시작하는 파일과 폴더(`.git` 등)는 내용에 들어가지 않습니다. 에셋 데이터베이스와 같은 규칙입니다.

## 2. 프로젝트 쪽 파일

| 파일 | 내용 | git |
|---|---|---|
| `Packages/manifest.json` | 원하는 패키지와 출처·범위, 레지스트리 목록 | 커밋 |
| `Packages/lock.json` | 실제로 쓴 버전, 출처, git 커밋, 내용 해시(`sha256-…`) | 커밋 |
| `Assets/Packages/<이름>/` | 설치된 복사본. 안에 `.gitignore`가 있어 커밋되지 않음 | 제외 |
| `Assets/Packages/<이름>/` (embed 후) | 프로젝트의 파일. 편집할 수 있음 | 커밋 |
| 사용자 캐시 | 받은 패키지 원본. 프로젝트끼리 공유. `BDG_PKG_CACHE` 또는 `%LOCALAPPDATA%/Bidulgi/PackageCache` | 제외 |

```json
{
  "dependencies": {
    "com.studio.props": "file:../SharedPackages/props",
    "com.studio.ai": "git+https://github.com/studio/ai.git#v2.1.0",
    "com.bdg.tween": "^1.0.0"
  },
  "registries": ["https://example.com/bidulgi/index.json"]
}
```

## 3. 출처

| 쓰는 법 | 출처 |
|---|---|
| `file:../props`, `C:/pkgs/props` | 로컬 폴더(개발 중인 패키지). 그 자리에서 읽습니다 |
| `file:props-1.2.0.bdgpkg`, `https://…/props-1.2.0.bdgpkg` | `bdg pkg pack`으로 만든 패키지 파일(.bpak 형식) |
| `git+https://host/x.git#v1.2.0`, `https://host/x.git#<커밋>` | git. `git` 프로그램을 실행합니다(라이브러리 없음). 태그·브랜치·커밋 |
| `^1.2.0`, `~1.2`, `>=1.0 <2.0`, `1.x`, `*` | 레지스트리에서 범위에 맞는 최신 버전 |

레지스트리는 서버가 아니라 **정적 JSON 색인 파일**입니다(웹이나 git 저장소에 두면 됩니다). 상대 경로는 색인 파일 기준입니다.

```json
{"packages": {"com.bdg.tween": {
  "1.0.0": {"source": "git+https://host/tween.git#v1.0.0", "hash": "sha256-…"},
  "1.3.0": {"source": "tween-1.3.0.bdgpkg", "hash": "sha256-…"}
}}}
```

## 4. 버전 결정

- 패키지마다 **한 버전**만 씁니다(UPM 방식).
- 프로젝트가 적은 출처가 이깁니다. 다른 패키지가 같은 패키지를 범위로 요구하면, 고른 버전이 그 범위에 맞아야 합니다.
- 레지스트리 범위는 모든 요구를 만족하는 가장 높은 버전입니다. 프리릴리스(`-beta`)는 범위가 직접 적을 때만 고릅니다(npm과 같음).
- `lock.json`이 있으면 같은 결과가 나옵니다: 범위가 맞는 한 lock의 버전과 git 커밋을 씁니다. 새 버전은 `bdg pkg update`로만 받습니다.
- 충돌이 나면 누가 무엇을 요구했는지와 있는 버전을 한 줄로 알려 줍니다.

```
오류: 버전 충돌: com.test.b — 요구 [com.test.a 1.0.0 ^1.0.0, com.test.c 1.0.0 ^2.0.0]를 모두 만족하는 버전이 없음
(레지스트리에 있는 버전: 1.0.0, 1.5.0, 1.6.0, 2.0.0) → 한쪽 범위를 넓히거나, 요구하는 패키지를 업데이트하세요
```

## 5. 무결성과 오프라인

- 내용 해시는 파일마다 경로와 바이트를 경로 순서로 SHA-256한 값입니다. 텍스트 파일(.json·.prefab·.lua·.cs 등)은 CRLF를 LF로 읽으므로 git 설정과 상관없이 같은 값이 나옵니다.
- git·패키지 파일·레지스트리에서 받은 내용이 lock(또는 색인)의 해시와 다르면 설치를 거절합니다("무결성 오류"). 로컬 폴더는 개발 중이므로 lock만 갱신합니다.
- 캐시는 `<캐시>/<이름>/<해시 앞 16자>/`에 둡니다. lock에 있는 패키지는 캐시에서 바로 설치하고(해시를 다시 확인), 손상된 캐시는 지우고 다시 받습니다.
- `--offline`: 네트워크를 쓰지 않습니다. lock과 캐시가 있으면 설치가 됩니다.

## 6. 명령줄

```
bdg pkg add <폴더|.bdgpkg|git URL#태그|이름@범위> [--registry <index.json>]
bdg pkg remove <이름>
bdg pkg update [이름...]        # 이름이 없으면 전부
bdg pkg install                 # manifest + lock대로 (git pull 뒤에)
bdg pkg list
bdg pkg why <이름>              # 누가 이 패키지를 필요로 하는지
bdg pkg embed <이름>            # 프로젝트 안으로 (편집 가능)
bdg pkg pack [폴더] [--out 파일] # <이름>-<버전>.bdgpkg 와 해시
```

모든 명령에 `--project <dir>`, `--json`(결과 한 개의 JSON), `--offline`을 쓸 수 있습니다. `add 이름`처럼 범위 없이 레지스트리 패키지를 넣으면 manifest에는 `^<받은 버전>`이 적힙니다.

## 7. 에디터

- **Window › 패널 열기 › Package Manager**: Project 옆 탭으로 열립니다(기본 배치에는 없음).
- 위 칸에 폴더, git URL, 이름@범위를 넣고 **추가**. 목록에서 고른 패키지에 **업데이트**, **Embed**, **제거**, 그리고 **모두 업데이트**.
- 행의 툴팁: 설명, 라이선스, 필요로 하는 곳.
- 끝나면 에셋 데이터베이스가 다시 읽어 Project의 `Packages/<이름>`에 패키지 에셋이 나타납니다.
- 설치된 패키지의 에셋은 **읽기 전용**입니다: Project에서 이름 바꾸기·삭제, 프리팹 저장(Apply)이 거절되고 이유가 Console에 나옵니다. 장면에 놓거나 참조하는 것은 됩니다. 편집하려면 **Embed**.
- 패키지 에셋의 `.meta` GUID는 패키지 이름과 경로에서 정해집니다. 다른 컴퓨터에서 다시 설치해도 참조가 이어집니다.

## 8. 겹치는 폴더 (모드 대비)

`Packages/LayeredFs.h`는 "같은 경로에 파일이 여럿이면 어느 것이 이기나"를 정하는 층입니다. 패키지는 지금 `Assets/Packages/<이름>`에 읽기 전용 층으로 올라가고(`PackageManager::View()`), 나중에 MOD-1·MOD-2의 모드가 같은 층을 씁니다.

- 층은 폴더 + 보이는 위치(`""` = 맨 위, `Packages/com.x`) + 읽기 전용 여부입니다. 나중에 올린 층이 위입니다.
- `Resolve(path)`: 그 파일이 있는 가장 위 층. `List()`: 합친 목록과 가려진 층. `Writable(path)`: 그 경로를 맡는 층이 쓸 수 있는지.
- 모드의 `mod.json`은 `bdgpkg.json`과 같은 필드(이름·버전·엔진 범위·의존성)에 충돌·불러오는 순서를 더하면 됩니다. semver와 resolver를 그대로 씁니다.

## 9. 아직 없는 것

- 레지스트리 서명(minisign), 설치 때 권한 표시, `--dry-run`.
- 패키지별 C# 어셈블리, 네이티브 C++ 모듈 빌드, 에디터 전용(`Editor/`) 폴더를 게임 빌드에서 빼기.
- git·다운로드가 에디터를 잠깐 멈춥니다(큰 저장소는 명령줄 권장). 백그라운드 작업으로 옮길 예정.

## 10. 검사

- 단위 테스트 `BidulgiTests "packages"`: semver 범위, SHA-256 표준 값과 폴더 해시(CRLF·숨김 파일), 겹치는 폴더, manifest·lock 왕복, 레지스트리 resolver(최신 버전·lock 유지·update·충돌 문장·무결성 오류·제거), 엔진 범위·embed·패키지 안의 폴더 의존성, `bdg pkg`로 로컬 폴더와 임시 git 저장소(태그) 추가 → `--offline` 재설치 → 제거.
- 에디터 검사 `BDG_PKG_TEST=1` (CI 배율 1과 1.6667): 패널에서 폴더를 추가 → Project에 프리팹 → 장면에 배치 → 이름 바꾸기·저장 거절 → Embed 후 편집 가능.
  `packages test: panel=1 installed=1 project=1 readonly=1 instance=1 embed=1`
