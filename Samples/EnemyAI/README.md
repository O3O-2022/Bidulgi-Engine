# 적 AI 예제

순찰 → 소리를 듣고 수색 → 보면 추격 → 공격 → 놓치면 잊고 순찰로 복귀. [길찾기](../../Docs/features/navigation.md), [행동 트리](../../Docs/features/behavior-tree.md), [감지](../../Docs/features/perception.md)를 함께 씁니다.

- 에디터: `bdg open Samples/EnemyAI` 뒤 Play.
- PC 빌드: `bdg build --project Samples/EnemyAI --out <폴더>`
- WASD 이동, Space 소리 내기. 2초 동안 아무것도 누르지 않으면 플레이어가 스스로 시연합니다.

화면 왼쪽의 "적 (디버그)" 창([OnGUI](../../Docs/features/on-gui.md))은 적의 행동 가지와 시야를 보여 줍니다(Shipping 빌드에서는 빠짐).

파일: `Assets/Enemy.btree`(행동 트리), `Assets/Enemy.lua`(공격 작업, 디버그 창), `Assets/Player.lua`(이동·시연·체력), `Scenes/Main.scene`.
