# {{GAME_NAME}}

비둘기 엔진 **픽셀 점프 템플릿**(2D, Lua)으로 만든 게임입니다. 그림은 전부 코드로 그린 것이고(다운로드·복사 없음), 같은 파일이 데스크톱에서도 브라우저에서도 돌아갑니다.
A small 2D Lua platformer from the Bidulgi Engine pixel hop template. Every picture is drawn by code; the same files run on the desktop and in the browser.

## 조작 / Controls

| | 키보드 | 터치 |
|---|---|---|
| 달리기 Run | A / D, ← → | ◀ ▶ 버튼 (누르고 있는 동안) |
| 점프 Jump | Space, W, ↑ | 점프 버튼 |

동전을 모으면 점수가 오르고 최고 점수는 저장됩니다. 구멍에 떨어지면 처음부터 다시 시작합니다.

## 직접 고쳐 보기 / Make it yours

- **레벨**: Scene 뷰 아래쪽의 도구 메뉴에서 **Tilemap**을 고르고 `Ground`를 선택한 다음 붓·지우개·사각형으로 칠하세요. `Hero.lua`는 칠한 타일을 그대로 바닥과 벽으로 씁니다.
  Pick the Tilemap tool, select `Ground` and paint; the script uses every painted tile as solid.
- **그림**: `Assets/Sprites/*.png`를 바꾸면 됩니다. `hero_px.png`는 16×16 칸 8개짜리 시트(대기 2, 달리기 4, 점프, 낙하)이고 `Hero` 오브젝트의 `SpriteAnimator`가 클립으로 나눕니다. 새 그림은 Project 패널에서 Scene 뷰로 끌어다 놓으면 `Sprite`가 됩니다. 파일 이름이 `_px`로 끝나면 픽셀 아트(부드럽게 늘리지 않음)입니다.
- **카메라**: `Main Camera`는 직교 카메라(`Camera > Orthographic`)이고 크기는 `Orthographic Size`입니다. Scene 뷰의 보기 방향 메뉴에서 **2D**를 고르면 같은 시점으로 편집합니다.

## 실행 / Run

- 에디터: 이 폴더를 열고 ▶ Play. Editor: open this folder, press Play.
- 데스크톱 게임 Desktop game: `bdg build`, then `Builds/Windows-Development/{{GAME_NAME}}.exe`.
- **웹 Web**: `bdg build --platform web`, then `bdg serve Builds/Web-Development` (needs the prebuilt web player: Docs/architecture/web-export.md).

## 구조 / Structure

```
Scenes/Main.scene          the Ground Tilemap, clouds, the hero (Sprite sheet + SpriteAnimator), coins, the HUD with three touch buttons
Assets/Game/Hero.lua       the whole game (reads the Tilemap, moves, jumps, plays clips, coins, score, saved best, restart)
Assets/Sprites/*.png       hero_px (8 cells), tiles_px (grass, dirt), coin_px (4 cells), cloud_px — made by tools/gen_pixelhop.py of the engine repo
Input/                     Left, Right, Jump (keyboard)
Assets/Audio/*.wav         generated sounds (CC0)
```
