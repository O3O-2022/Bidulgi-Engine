# {{GAME_NAME}}

비둘기 엔진 **웹 러너 템플릿**(Lua)으로 만든 게임입니다. 같은 파일이 데스크톱에서도, 브라우저에서도 돌아갑니다.
A small Lua game made from the Bidulgi Engine web runner template: the same files run on the desktop and in the browser.

## 조작 / Controls

| | 키보드 | 터치 |
|---|---|---|
| 달리기 Run | A / D, ← → | ◀ ▶ 버튼 (한 번 누르면 그쪽으로 계속, 다시 누르면 멈춤) |
| 점프 Jump | Space, W, ↑ | 점프 버튼 |

동전을 모으면 점수가 오르고, 최고 점수는 저장됩니다. 떨어지면 처음부터 다시 시작합니다 (최고 점수는 남음).
Collect coins for score; the best score is saved. Fall off and the run restarts (the best score stays).

## 실행 / Run

- 에디터: 이 폴더를 열고 ▶ Play. Editor: open this folder, press Play.
- 데스크톱 게임 Desktop game: `bdg build`, then `Builds/Windows-Development/{{GAME_NAME}}.exe`.
- **웹 Web**: `bdg build --platform web`, then `bdg serve Builds/Web-Development` and open http://localhost:8080/ (needs the prebuilt web player next to bdg.exe: Docs/architecture/web-export.md).

## 구조 / Structure

```
Scenes/Main.scene          platforms (cubes), coins (spheres), the hero, the camera, the HUD with three touch buttons
Assets/Game/Runner.lua     the whole game (move, jump, platforms, coins, score, saved best, restart); the platform list
                           at the top must match the platform cubes of the scene
Input/                     Left, Right, Jump (keyboard)
Assets/Audio/*.wav         generated sounds (CC0)
```
Lua only (no C#), so `bdg build --platform web` works without any change.
