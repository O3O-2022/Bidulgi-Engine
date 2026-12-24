# 9. 패키지

[← 문서 처음](../README.md) · [이전: 디버깅](08-debugging.md) · [다음: AI와 bdg CLI·MCP](10-ai-cli-mcp.md)

에셋·스크립트·프리팹을 프로젝트끼리 나눠 씁니다. 패키지는 `bdgpkg.json`이 있는 폴더이고, 모든 파일이 텍스트라 git으로 공유됩니다.

## 1. Package Manager 열기

**Window > 패널 열기 > Package Manager**(기본 배치에는 없음). Project 옆에 탭으로 열립니다.

<img src="../images/packages.jpg" width="100%" alt="Package Manager 탭">

## 2. 패키지 추가

위쪽 칸에 폴더, `.bdgpkg` 파일, `git URL#태그`, `이름@범위`를 적고 **추가**. 명령줄도 같습니다:

```powershell
bdg pkg add ../props                       # 폴더
bdg pkg add https://host/x.git#v1.2.0      # git 태그
bdg pkg list
bdg pkg why com.test.crate                 # 왜 들어왔는지
```

프로젝트에 남는 파일은 `Packages/manifest.json`과 `Packages/lock.json`(둘 다 커밋). 다른 사람은 `git pull` 뒤 `bdg pkg install`.

<img src="../images/packages.jpg" width="100%" alt="추가 칸과 업데이트·Embed·제거·모두 업데이트 버튼, 설치된 com.test.crate">

## 3. 읽기 전용과 Embed

설치한 패키지의 에셋은 읽기 전용입니다(이름 바꾸기·지우기·프리팹 Apply는 거절되고 이유가 Console에 나옴). 장면에 놓고 참조하는 것은 됩니다.
고치고 싶으면 줄을 골라 **Embed**(또는 `bdg pkg embed <이름>`): `Assets/Packages/<이름>/`으로 복사되어 편집할 수 있고 git에 커밋됩니다.

<img src="../../docs-media/svg/packages-layers.svg" width="100%" alt="같은 경로에 파일이 여럿이면 가장 위 층이 이깁니다: 모드(예정), 패키지, 프로젝트 Assets">

## 4. 업데이트·제거·만들기

줄을 골라 **업데이트**·**제거**, 전부는 **모두 업데이트**. 명령줄은 `bdg pkg update [이름]`, `bdg pkg remove <이름>`. 내 폴더를 패키지 파일로 묶으려면 `bdg pkg pack [폴더]` → `<이름>-<버전>.bdgpkg`. 모든 `pkg` 명령은 `--json`·`--offline`을 받습니다.

<img src="../images/packages.jpg" width="100%" alt="Package Manager의 상태 줄: 변경 없음, lock.json과 같음">

## 더 알아보기

[패키지 시스템](../features/packages.md) · [외부 라이브러리·패키지 구조](../architecture/libraries-and-packaging.md)

---

[← 문서 처음](../README.md) · [이전: 디버깅](08-debugging.md) · [다음: AI와 bdg CLI·MCP](10-ai-cli-mcp.md)
