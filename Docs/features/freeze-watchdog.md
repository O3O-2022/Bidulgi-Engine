# 멈춤 감시 (freeze watchdog)

에디터의 메인 루프가 **5초 넘게** 앞으로 가지 못하면 (그리고 일부러 기다리는 중이 아니면), 감시 스레드가 메인 스레드가 어디서 멈췄는지 호출 스택을 `Bidulgi.log`에 남깁니다.

```
[warn] freeze: the main loop has not advanced for 5.3 s; the main thread is at:
[warn]   #3 BidulgiEditor.exe!InjectFreezeTest+0x4B (freeze.inl:10)
[warn]   #4 BidulgiEditor.exe!bdg_engine_run+0x11A2 (Engine.cpp:2961)
```

- 스택은 `SuspendThread` + `RtlVirtualUnwind`로 잠깐 멈추고 읽습니다(그 사이에는 힙도 로그도 쓰지 않아서 교착이 없습니다). 이름은 실행 파일 옆의 `.pdb`가 있으면 `모듈!함수+오프셋 (파일:줄)`, 없으면 `모듈+오프셋`입니다. Release 빌드도 PDB를 함께 만듭니다(코드는 같습니다).
- 멈춤이 계속되면 15초마다 그때의 스택을 다시 남깁니다. 아무것도 업로드하지 않습니다.
- 끄기: 환경 변수 `BDG_NO_WATCHDOG=1`. 디버거가 붙어 있으면 켜지 않습니다.
- 코드: `Engine/Core/FreezeWatchdog.h/.cpp` (메인 루프가 `FreezeBeat()`을 부르고, 유휴 대기는 `FreezeWaiting`으로 감쌉니다). 시험: `BDG_FREEZE_TEST=1` (CI).
