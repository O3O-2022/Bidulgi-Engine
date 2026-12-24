# Python 에디터 도구 (QUEUE 5-4)

프로젝트의 `Tools/*.py`가 에디터 메뉴와 검사를 더합니다. **PC에 이미 설치된 Python 3**을 자식 프로세스로 실행합니다.

> **사양 변경:** 처음 설계는 CPython 임베드였지만 임베드하지 않습니다. 내려받을 것도 새 라이브러리도 없고, 스크립트가 죽거나 멈춰도 에디터는 그대로입니다. Python이 없으면 `Tools` 메뉴가 설치 방법을 알려 주며, 엔진은 아무것도 내려받지 않습니다.

```python
import bdg

@bdg.menu("Tools/적 줄 세우기")
def line_up():
    with bdg.undo("적 줄 세우기"):          # 되돌리기 한 번
        for i, go in enumerate(bdg.find_all(component="Health")):
            go.set("pos", [i * 2, 0, 0])

@bdg.validator
def nameless():
    return [bdg.problem("이름 없는 오브젝트", "찾기 어려움", go) for go in bdg.find_all() if not go.name]
```

## 함수

| 함수 | 뜻 |
|---|---|
| `bdg.menu("Tools/…")` | 메뉴 항목 (메뉴 막대의 `Tools`; `/`는 `›`로 표시) |
| `bdg.validator` | 돌려준(또는 yield한) 문제를 **문제** 탭에 표시. 장면이 바뀌고 0.5초 뒤 다시 실행. 장면을 바꿀 수 없음 |
| `bdg.undo("이름")` | 안의 변경을 되돌리기 한 번으로 |
| `bdg.find_all(name=, component=)`, `bdg.find(name)`, `bdg.selection()` | 오브젝트 (`name`은 `*`, `?`) |
| `go.get(path)`, `go.set(path, value)` | `"Health.hp"`, `"pos"`, `"rot"`, `"scale"`, `"name"` |
| `bdg.spawn(prefab 또는 이름, position)`, `go.delete()`, `go.add_component(type)` | 추가·삭제 |
| `bdg.problem(what, effect, target)`, `bdg.log(...)`, `print` | 문제 한 줄, Console 출력 |

`easy-api.md`의 `find_all(tag=)`, `scatter`, `assets`, `table`은 아직 없습니다.

## 안전

- 스크립트가 있는 프로젝트를 처음 열면 **허용할지 묻고**, 답하기 전에는 아무것도 실행하지 않습니다. 답은 프로젝트 밖(`%LOCALAPPDATA%/Bidulgi/python-trust.txt`)에 저장합니다. 한번 허용하면 파일이 바뀌어도 다시 묻지 않습니다.
- `import bdg`(또는 `from bdg`)가 있는 `.py`만 읽습니다.
- 시간 제한: 메뉴 30초, 목록·검사 10초. 실행 중에는 **중지** 버튼이 뜹니다. 프로세스와 그 자식은 함께 끝납니다.
- 모든 변경은 명령 버스를 거치므로 되돌릴 수 있습니다. 다만 스크립트가 직접 파일을 쓰는 것은 막지 않습니다(일반 Python).
- 오류는 `Tools/x.py:12: ValueError: …`로 Console에 남고 누르면 그 파일이 열립니다.

## 구조

`Engine/Python/bdg.py`(에디터 옆 `python/`에 복사)가 스크립트를 실행하는 프로그램이자 `import bdg` 모듈입니다. 표준 입출력으로 한 줄에 JSON 하나를 주고받고(MCP와 같은 방식의 줄 단위 JSON), 에디터(`Engine/Runtime/PyTools.*`)가 메인 스레드에서 답합니다. 파일 변경은 1초마다 확인합니다. 검사: `BDG_PYTOOLS_TEST` (Python이 없으면 `python=0`으로 건너뜀).

`BDG_PYTHON`으로 다른 인터프리터를 지정할 수 있습니다(`none` = 없는 것으로).
