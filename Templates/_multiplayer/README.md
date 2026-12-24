# 멀티플레이 기본 (N-5)

`bdg new <폴더> --multiplayer` 또는 허브 "새 프로젝트"의 **멀티플레이 기본**을 켜고 만든 프로젝트에 이 폴더의 파일이 더해집니다.

- **Play** 는 리슨 서버로 시작합니다. 에디터가 호스트(Player 0)이고 클라이언트 창이 하나 더 뜹니다 (프로젝트 설정 → 멀티플레이 → 인원).
- `Scenes/Main.scene` 에 GameMode · PlayerStart 두 개 · PlayerProto(NetworkObject + NetworkTransform)가 들어 있습니다. 접속한 사람마다 PlayerProto 복사본이 생깁니다.
- `Assets/Scripts/`
  - `NetPlayer.cs` — 주인이 WASD/화살표/왼쪽 스틱으로 움직입니다 (예측, 서버가 속도를 확인).
  - `GameRules.cs` — `[ServerOnly]`: 서버에서만 돕니다 (입장·퇴장 기록).
  - `PlayerView.cs` — `[ClientOnly]`: 화면이 있는 곳에서만 돕니다 (전용 서버 제외). 다른 플레이어가 움직이면 한 번 기록합니다.
- 스크립트 빌드: `dotnet build Game.csproj` (에디터가 바뀐 스크립트를 다시 불러옵니다).

자세한 내용: 엔진 저장소 `Docs/features/multiplayer.md`.
