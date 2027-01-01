// GX-2: building a graph faster (Docs/features/graph-build.md). Part of GraphEditor:
//   - the catalog: every node the editor can add, with a Korean name, a one-line description and search words;
//   - a wire let go on the empty canvas opens a list with only the nodes that can join that pin (all four pin kinds),
//     a dashed ghost shows where the hot one will land, and "값 직접 쓰기" / "새 변수로 만들기" sit in the same list;
//   - the node list on the left (favourites, often used here, all by category) that rows can be dragged out of.
#include "Assets/AssetDatabase.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphDoc.h"
#include "Graph/GraphText.h"
#include "Render3D/MaterialGraphDoc.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "VFX/VfxGraph.h"
#include "Runtime/GraphEditor.h"
#include "AI/BtGraphDoc.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>

namespace bdg {

namespace {
constexpr float kOpW = 124, kNodeW = 184;
constexpr float kListRow = 20, kSearchH = 26;

Color A(Color c, float a) { return {c.r, c.g, c.b, a}; }
bool In(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
std::string Lower(std::string s) {
  for (char& c : s)
    if ((unsigned char)c < 128) c = (char)std::tolower((unsigned char)c);
  return s;
}
// a pin takes what has its type, or anything of unknown type; a text pin shows any value as text
bool Compat(const std::string& in, const std::string& out) { return in == out || in == "any" || out == "any" || in == "text" || (in == "number" && out == "vector") || (in == "vector" && out == "number"); } // (a material number widens to a vector and a vector narrows: the compiler converts)
std::string Quote(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o + "\"";
}

struct Info {
  const char* op;
  const char* ko;    // Korean name
  const char* desc;  // one line
  const char* words; // more words the search finds it by
};
const Info kInfo[] = {
    {"Event.Start", "시작할 때", "게임이 시작될 때 한 번 실행합니다.", "시작 처음 start"},
    {"Event.Update", "매 프레임", "화면이 그려질 때마다 실행합니다. dt는 지난 프레임부터 걸린 시간입니다.", "업데이트 프레임 update tick"},
    {"Event.FixedUpdate", "고정 간격마다", "물리와 같은 고정된 간격마다 실행합니다.", "고정 업데이트 물리 fixed"},
    {"Event.OnCollisionEnter", "부딪힐 때", "다른 물체와 부딪히는 순간 실행합니다. other에 부딪힌 물체가 들어옵니다.", "충돌 부딪 닿 collision"},
    {"Event.OnCollisionExit", "떨어질 때", "부딪혀 있던 물체와 떨어지는 순간 실행합니다.", "충돌 끝 떨어 collision exit"},
    {"Event.OnTriggerEnter", "영역에 들어갈 때", "트리거 영역에 들어가는 순간 실행합니다.", "트리거 들어 진입 trigger"},
    {"Event.OnTriggerExit", "영역에서 나갈 때", "트리거 영역에서 나가는 순간 실행합니다.", "트리거 나가 trigger exit"},
    {"Event.OnNavArrived", "목적지에 도착할 때", "NavAgent가 가라고 한 곳에 도착하면 실행합니다.", "길찾기 도착 이동 nav arrived"},
    {"Event.OnNavFailed", "길이 없을 때", "NavAgent가 갈 길을 찾지 못하면 실행합니다.", "길찾기 실패 막힘 nav failed"},
    {"Event.OnTargetSeen", "대상이 보일 때", "AIPerception이 대상을 새로 보면 실행합니다. other에 대상이 들어옵니다.", "감지 시야 발견 seen"},
    {"Event.OnTargetLost", "대상을 잊을 때", "보이지도 들리지도 않은 지 forgetTime이 지나면 실행합니다.", "감지 놓침 lost"},
    {"Event.OnNoiseHeard", "소리를 들을 때", "AI.MakeNoise 소리가 들리면 실행합니다.", "감지 청각 소리 noise"},
    {"Branch", "만약 (분기)", "조건이 참이면 true 쪽, 거짓이면 false 쪽으로 갑니다.", "조건 if 분기 갈림 branch"},
    {"For", "반복하기", "from부터 to 전까지 body를 반복하고, 끝나면 then으로 갑니다. index가 몇 번째인지 알려 줍니다.", "루프 반복 for loop 횟수"},
    {"Set", "변수에 넣기", "var로 이름 붙인 변수에 value를 저장합니다.", "변수 저장 대입 set variable"},
    {"Log", "로그 남기기", "Console에 글자를 한 줄 남깁니다.", "출력 로그 print log 디버그"},
    {"Expr", "식 (계산식)", "여러 값을 식으로 계산합니다. 입력을 늘릴 수 있습니다.", "수식 계산 expression expr"},
    {"Op.<", "작다", "a가 b보다 작으면 참입니다.", "미만 비교 less"},
    {"Op.<=", "작거나 같다", "a가 b보다 작거나 같으면 참입니다.", "이하 비교 less equal"},
    {"Op.>", "크다", "a가 b보다 크면 참입니다.", "초과 비교 greater"},
    {"Op.>=", "크거나 같다", "a가 b보다 크거나 같으면 참입니다.", "이상 비교 greater equal"},
    {"Op.==", "같다", "a와 b가 같으면 참입니다.", "동일 비교 equal"},
    {"Op.!=", "다르다", "a와 b가 다르면 참입니다.", "같지 않다 비교 not equal"},
    {"Op.And", "그리고", "a와 b가 모두 참이면 참입니다.", "and 논리곱 동시에"},
    {"Op.Or", "또는", "a와 b 중 하나라도 참이면 참입니다.", "or 논리합"},
    {"Op.Not", "아니다 (반대로)", "참이면 거짓, 거짓이면 참으로 뒤집습니다.", "not 부정 반전"},
    {"Op.+", "더하기", "a + b 를 계산합니다.", "합 덧셈 plus add 합계"},
    {"Op.-", "빼기", "a - b 를 계산합니다.", "뺄셈 차 minus subtract"},
    {"Op.*", "곱하기", "a × b 를 계산합니다.", "곱셈 times multiply 배"},
    {"Op./", "나누기", "a ÷ b 를 계산합니다. b가 0이면 오류입니다.", "나눗셈 divide 몫"},
    {"Op.%", "나머지", "a를 b로 나눈 나머지를 계산합니다.", "모듈로 mod modulo"},
    {"Op.Min", "작은 쪽", "a와 b 중 작은 값을 고릅니다.", "최소 min 최솟값"},
    {"Op.Max", "큰 쪽", "a와 b 중 큰 값을 고릅니다.", "최대 max 최댓값"},
    {"Op.Abs", "절댓값", "음수를 양수로 바꿉니다 (부호를 뗍니다).", "abs 부호"},
    {"Op.Clamp", "범위 안으로", "a를 lo와 hi 사이로 잘라 냅니다.", "클램프 제한 한계 clamp"},
};
const Info* FindInfo(const std::string& op) {
  for (const Info& i : kInfo)
    if (op == i.op) return &i;
  return nullptr;
}
struct ApiKo {
  const char* name;
  const char* ko;
  const char* words;
};
const ApiKo kApiKo[] = {
    {"Game.Find", "오브젝트 찾기", "이름 검색 find"},
    {"Nav.MoveTo", "그 자리로 가기", "길찾기 이동 걷기 move"},
    {"Nav.Follow", "따라가기", "길찾기 추격 쫓기 follow chase"},
    {"Nav.Stop", "걷기 멈추기", "길찾기 정지 stop"},
    {"Nav.Status", "걷기 상태", "길찾기 도착 실패 status"},
    {"Nav.Remaining", "남은 거리", "길찾기 거리 remaining"},
    {"AI.MakeNoise", "소리 내기", "감지 청각 noise sound"},
    {"AI.CanSee", "보이는지", "감지 시야 see"},
    {"AI.Target", "감지한 대상", "감지 대상 target"},
    {"BT.Get", "블랙보드 읽기", "행동 트리 blackboard get"},
    {"BT.Set", "블랙보드 쓰기", "행동 트리 blackboard set"},
    {"BT.Finish", "작업 끝내기", "행동 트리 성공 실패 finish"},
    {"Game.Spawn", "프리팹 만들어 내기", "생성 소환 스폰 spawn instantiate"},
    {"Game.Destroy", "오브젝트 없애기", "삭제 파괴 destroy"},
    {"Audio.Play", "소리 재생", "사운드 음악 효과음 play sound"},
    {"Vfx.Play", "이펙트 재생", "파티클 효과 vfx particle"},
    {"Vfx.Set", "이펙트 값 바꾸기", "파티클 파라미터 색 rate color parameter"},
    {"Audio.StopAll", "소리 모두 끄기", "정지 멈춤 stop"},
    {"Audio.SetGroupVolume", "소리 크기 정하기", "음량 볼륨 volume"},
    {"Physics.Raycast", "광선 쏘기", "레이캐스트 충돌 검사 raycast"},
    {"Physics.OverlapSphere", "구 안의 물체 찾기", "겹침 반경 overlap"},
    {"Debug.DrawLine", "디버그 선 그리기", "그리기 draw line"},
    {"Debug.DrawRay", "디버그 광선 그리기", "draw ray"},
    {"Debug.DrawArrow", "디버그 화살표 그리기", "draw arrow"},
    {"Debug.DrawBox", "디버그 상자 그리기", "draw box"},
    {"Debug.DrawSphere", "디버그 구 그리기", "draw sphere"},
    {"Debug.DrawCapsule", "디버그 캡슐 그리기", "draw capsule"},
    {"Debug.DrawText", "디버그 글자 그리기", "draw text"},
    {"Settings.Get", "설정 읽기", "옵션 get"},
    {"Settings.Set", "설정 바꾸기", "옵션 set"},
    {"Settings.Apply", "설정 적용하기", "옵션 apply"},
    {"Settings.Save", "설정 저장하기", "옵션 save"},
    {"Settings.IsSupported", "설정을 쓸 수 있는지", "지원 광선 supported"},
    {"Subtitle.Show", "자막 보이기", "대사 show"},
    {"Subtitle.Hide", "자막 숨기기", "대사 hide"},
    {"Game.Quit", "게임 끝내기", "종료 나가기 quit exit"},
    {"UI.Open", "화면(UI) 열기", "창 메뉴 open"},
    {"UI.Close", "화면(UI) 닫기", "창 메뉴 close"},
    {"Input.Pressed", "키를 누른 순간", "입력 버튼 눌림 pressed"},
    {"Input.Released", "키에서 뗀 순간", "입력 버튼 뗌 released"},
    {"Input.Down", "키를 누르고 있는 동안", "입력 버튼 누름 down hold"},
    {"Game.Wait", "기다리기 (초)", "지연 딜레이 delay wait"},
    {"Game.WaitUntil", "될 때까지 기다리기", "조건 wait until"},
    {"Game.NextFrame", "다음 프레임까지 기다리기", "next frame"},
    {"Game.WaitForEvent", "이벤트 기다리기", "wait event"},
    {"Events.Emit", "이벤트 보내기", "신호 emit send"},
    {"Ragdoll.Enable", "래그돌 켜기", "ragdoll enable"},
    {"Ragdoll.Disable", "래그돌 끄기", "ragdoll disable"},
    {"Ragdoll.BlendTo", "래그돌과 섞기", "ragdoll blend"},
    {"Ragdoll.Hit", "래그돌 맞히기", "ragdoll hit 충격"},
};
const ApiKo* FindApiKo(const std::string& name) {
  for (const ApiKo& a : kApiKo)
    if (name == a.name) return &a;
  return nullptr;
}
std::string Cat(const std::string& op) {
  if (IsGraphEventOp(op)) return "이벤트";
  if (op == "Branch" || op == "For" || op == "Set" || op == "Log") return "흐름";
  if (op == "Expr" || FindGraphOp(op)) return "연산";
  if (FindGraphApi(op)) return "쉬운 API";
  return "컴포넌트";
}
const char* const kCategories[] = {"이벤트", "흐름", "작업", "연산", "쉬운 API", "컴포넌트", "값", "UV", "텍스처", "수학"}; // (the last four: material graph nodes)
constexpr const char* kReserved[] = {"dt", "time", "frame", "self", "pi", "true", "false"};
} // namespace

// ---------------- the catalog ----------------
const std::vector<GraphEditor::Entry>& GraphEditor::Catalog() {
  if (!catalog_.empty()) return catalog_;
  if (lib_.empty()) lib_ = BuildGraphNodeLibrary();
  if (const GraphDoc* bd = Doc(); bd && bd->behavior) { // a behavior tree: its own nodes (AI/BtGraphDoc)
    for (const BtNodeInfo& info : BtNodes()) {
      Entry e;
      e.op = info.op;
      e.label = std::string(info.ko);
      e.desc = info.desc;
      e.words = std::string(info.ko) + " " + info.op + " " + info.desc;
      e.category = IsBtComposite(info.op) ? "흐름" : "작업";
      e.spec = MakeSpec(FreshNode(e.op));
      catalog_.push_back(std::move(e));
    }
    return catalog_;
  }
  if (const GraphDoc* md = Doc(); md && md->material) { // a material graph: its own nodes (Render3D/MaterialGraph)
    for (const MatNodeSpec& ms : MaterialNodeLibrary()) {
      if (md->vfx && !vfx::CustomNodes().count(ms.name)) continue; // only the nodes the CPU can run too
      Entry e;
      e.op = "Mat." + ms.name;
      e.label = ms.korean + "  " + ms.name;
      e.desc = ms.description;
      e.words = ms.korean + " " + ms.name + " " + ms.category + " " + ms.description;
      e.category = ms.category;
      e.spec = MakeSpec(FreshNode(e.op));
      catalog_.push_back(std::move(e));
    }
    return catalog_;
  }
  auto add = [&](const std::string& op, std::string label, std::string desc, std::string words) {
    Entry e;
    e.op = op;
    e.label = std::move(label);
    e.desc = std::move(desc);
    e.words = std::move(words);
    e.category = Cat(op);
    e.spec = MakeSpec(FreshNode(op));
    catalog_.push_back(std::move(e));
  };
  if (const GraphDoc* fd = Doc()) { // this graph's functions, first
    for (const GraphFunctionDecl& f : fd->graph->functions) {
      if (f.name == fn_) continue; // a function cannot call itself
      add("Call." + f.name, "함수  " + f.name, "이 그래프의 함수 " + f.name + "을 실행합니다.", "함수 function call 호출 " + f.name);
      catalog_.back().category = "흐름";
    }
    if (!fn_.empty()) add("Fn.Return", "반환  Return", "함수를 끝내고 부른 곳으로 돌아갑니다.", "반환 return 끝 돌아가기");
  }
  for (const char* op : {"Event.Start", "Event.Update", "Event.FixedUpdate", "Event.OnCollisionEnter", "Event.OnCollisionExit", "Event.OnTriggerEnter", "Event.OnTriggerExit",
                         "Event.OnNavArrived", "Event.OnNavFailed", "Event.OnTargetSeen", "Event.OnTargetLost", "Event.OnNoiseHeard", "Branch", "For", "Set", "Log", "Expr"}) {
    const Info* i = FindInfo(op);
    const std::string en = std::string(op).rfind("Event.", 0) == 0 ? std::string(op).substr(6) : op;
    add(op, std::string(i->ko) + "  " + en, i->desc, std::string(i->words) + " " + i->ko + " " + en);
  }
  for (const GraphOpInfo& o : GraphOps()) {
    const Info* i = FindInfo(o.op);
    if (i) add(o.op, std::string(i->ko) + "  " + o.Label(), i->desc, std::string(i->words) + " " + i->ko + " " + o.name + " " + o.symbol);
    else add(o.op, o.Label(), o.name, o.name + " " + o.symbol);
  }
  for (const GraphApiInfo& a : GraphApiNodes()) {
    const ApiKo* k = FindApiKo(a.name);
    add(a.op, k ? std::string(k->ko) + "  " + a.name : a.name, std::format("쉬운 API {}: C#과 Lua에서 부르는 이름과 같습니다.{}", a.name, a.pure ? " 값만 돌려줍니다 (실행선 없음)." : ""),
        std::string(k ? k->ko : "") + " " + (k ? k->words : "") + " " + a.name + " api 쉬운");
  }
  for (const GraphNodeDesc& n : lib_) {
    std::string desc, words = "컴포넌트 " + n.component + " " + n.member + " " + n.id;
    switch (n.kind) {
      case GraphNodeDesc::Kind::Call: desc = std::format("{}의 {} 함수를 부릅니다.", n.component, n.member); words += " 함수 호출 call"; break;
      case GraphNodeDesc::Kind::Pure: desc = std::format("{}의 {} 값을 계산합니다 (실행선 없음).", n.component, n.member); words += " 함수 계산 pure"; break;
      case GraphNodeDesc::Kind::Get: desc = std::format("{}의 {} 값을 읽습니다.", n.component, n.member); words += " 읽기 가져오기 get 값"; break;
      case GraphNodeDesc::Kind::Set: desc = std::format("{}의 {} 값을 바꿉니다 (되돌리기 가능).", n.component, n.member); words += " 쓰기 정하기 바꾸기 set 값"; break;
    }
    add(n.id, n.id, desc, words);
  }
  return catalog_;
}

// ---------------- what can join a pin ----------------
std::vector<GraphEditor::LinkChoice> GraphEditor::LinkChoices(const std::string& node, const std::string& pin, LinkSide side) {
  std::vector<LinkChoice> out;
  const GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(node) : nullptr;
  if (!n) return out;
  const std::string want = side == LinkSide::In ? PinType(*n, pin, true) : side == LinkSide::Out ? PinType(*n, pin, false) : "exec";
  for (const Entry& e : Catalog()) {
    const Spec& s = e.spec;
    LinkChoice c{e.op, e.label, e.desc, e.category, e.words, {}};
    bool ok = false;
    switch (side) {
      case LinkSide::In: // the new node's output feeds this input
        for (size_t k = 0; k < s.out.size() && !ok; ++k)
          if (Compat(want, k < s.outType.size() ? s.outType[k] : "any")) { c.pin = s.out[k]; ok = true; }
        break;
      case LinkSide::Out: // this output feeds one of the new node's inputs
        for (size_t k = 0; k < s.in.size() && !ok; ++k) {
          if (e.op == "Set" && s.in[k] == "var") continue; // the variable's name is text, not a wire
          if (Compat(k < s.inType.size() ? s.inType[k] : "any", want)) { c.pin = s.in[k]; ok = true; }
        }
        break;
      case LinkSide::ExecOut: ok = s.execIn; break; // the new node runs after this exec pin
      case LinkSide::ExecIn:                         // the new node runs before this one
        if (!s.execOut.empty() && !IsGraphEventOp(n->op)) { c.pin = s.execOut[0]; ok = true; }
        break;
    }
    if (ok) out.push_back(std::move(c));
  }
  return out;
}

void GraphEditor::Place(const Entry& e, PartKind kind, const std::string& pin, float gx, float gy, float& x, float& y) {
  GraphNode n = FreshNode(e.op);
  n.x = n.y = 0;
  float px = 0, py = 0;
  if (!PinGraph(n, e.spec, kind, pin, px, py)) px = py = 0;
  x = std::round(gx - px);
  y = std::round(gy - py);
}

std::string GraphEditor::AddLinked(EditorModel& model, const LinkChoice& c, const std::string& node, const std::string& pin, LinkSide side, float gx, float gy) {
  GraphDoc* d = Doc();
  if (!d) return {};
  const GraphNode* target = d->graph->Find(node);
  if (!target || !target->raw.empty()) return {};
  const Entry* e = nullptr;
  for (const Entry& x : Catalog())
    if (x.op == c.op) { e = &x; break; }
  if (!e) return {};
  GraphNode n = FreshNode(c.op);
  const PartKind kind = side == LinkSide::In ? PartKind::OutDot : side == LinkSide::Out ? PartKind::InDot : side == LinkSide::ExecOut ? PartKind::ExecIn : PartKind::ExecOut;
  Place(*e, kind, c.pin, gx, gy, n.x, n.y);
  auto refOf = [](const Spec& s, const std::string& id, const std::string& p) { return s.out.empty() || s.out[0] == p ? id : id + "." + p; };
  auto setIn = [](GraphNode& g, const std::string& p, const std::string& text) {
    auto it = std::find_if(g.in.begin(), g.in.end(), [&](const GraphNodeIn& i) { return i.pin == p; });
    if (it == g.in.end()) {
      GraphNodeIn i;
      i.pin = p;
      i.text = text;
      g.in.push_back(std::move(i));
    } else it->text = text;
  };
  GraphNode t = *target;
  bool editTarget = false;
  switch (side) {
    case LinkSide::In: setIn(t, pin, refOf(e->spec, n.id, c.pin)); editTarget = true; break;
    case LinkSide::Out: setIn(n, c.pin, refOf(SpecOf(*target), node, pin)); break;
    case LinkSide::ExecOut: n.after = pin == "then" ? node : node + "." + pin; break;
    case LinkSide::ExecIn: t.after = c.pin == "then" ? n.id : n.id + "." + c.pin; editTarget = true; break;
  }
  std::vector<std::pair<std::string, std::string>> edits = {{n.id, Graph::NodeLine(n)}};
  if (editTarget) edits.emplace_back(node, Graph::NodeLine(t));
  ApplyEdits(model, "add " + n.id, edits);
  selected_ = {n.id};
  return n.id;
}

bool GraphEditor::Linked(const std::string& newId, const LinkChoice& c, const std::string& node, const std::string& pin, LinkSide side) const {
  const GraphDoc* d = Doc();
  if (!d) return false;
  const GraphNode* nn = d->graph->Find(newId);
  const GraphNode* t = d->graph->Find(node);
  if (!nn || !t || !nn->error.empty()) return false;
  auto reads = [](const GraphNode& g, const std::string& p, const std::string& id, const std::string& idPin) {
    const GraphNodeIn* in = g.Input(p);
    return in && (in->text == id || in->text == id + "." + idPin);
  };
  switch (side) {
    case LinkSide::In: return reads(*t, pin, newId, c.pin) && Compat(PinType(*t, pin, true), PinType(*nn, c.pin, false));
    case LinkSide::Out: return reads(*nn, c.pin, node, pin) && Compat(PinType(*nn, c.pin, true), PinType(*t, pin, false));
    case LinkSide::ExecOut: return nn->after == node || nn->after == node + "." + pin;
    case LinkSide::ExecIn: return t->after == newId || t->after == newId + "." + c.pin;
  }
  return false;
}

namespace {
// `from` -> `to` where an expression reads the variable: a whole name, not inside '…' or "…", not the member of "a.b".
std::string Renamed(const std::string& text, const std::string& from, const std::string& to) {
  std::string out;
  auto part = [](unsigned char c) { return std::isalnum(c) || c == '_' || c >= 0x80; };
  char quote = 0;
  for (size_t i = 0; i < text.size();) {
    const unsigned char c = (unsigned char)text[i];
    if (quote) {
      if (c == quote) quote = 0;
      out += text[i++];
      continue;
    }
    if (c == '\'' || c == '"') {
      quote = (char)c;
      out += text[i++];
      continue;
    }
    if (!part(c)) {
      out += text[i++];
      continue;
    }
    size_t j = i;
    while (j < text.size() && part((unsigned char)text[j])) ++j;
    const std::string word = text.substr(i, j - i);
    out += word == from && !(i > 0 && text[i - 1] == '.') ? to : word;
    i = j;
  }
  return out;
}
} // namespace

bool GraphEditor::RenameVariable(EditorModel& model, const std::string& from, const std::string& to) {
  GraphDoc* d = Doc();
  if (!d || from == to || to.empty() || std::isdigit((unsigned char)to[0])) return false;
  for (const char c : to)
    if (!std::isalnum((unsigned char)c) && c != '_' && (unsigned char)c < 0x80) return false; // a name an expression can read
  for (const char* r : kReserved)
    if (to == r) return false;
  if (d->graph->Find(to)) return false;
  Graph g;
  g.vars = d->graph->vars;
  bool found = false;
  for (GraphVarDecl& v : g.vars) {
    if (v.name == to) return false;
    if (v.name == from) v.name = to, found = true;
  }
  if (!found) return false;
  std::set<std::string> gets; // Get nodes: their pin carries the name too, and others read them as "node.pin"
  for (const GraphNode& n : d->graph->nodes)
    if (n.op == "Expr" && n.raw.empty() && std::any_of(n.in.begin(), n.in.end(), [&](const GraphNodeIn& i) { return i.pin == from && i.text == from; })) gets.insert(n.id);
  std::vector<std::pair<std::string, std::string>> edits;
  for (const GraphNode& n : d->graph->nodes) {
    if (!n.raw.empty() || n.op == "Note") continue;
    GraphNode c = n;
    bool changed = false;
    for (GraphNodeIn& in : c.in) {
      std::string text = n.op == "Set" && in.pin == "var" ? (in.text == from ? to : in.text) : Renamed(in.text, from, to);
      for (const std::string& id : gets)
        if (text == id + "." + from) text = id + "." + to;
      if (gets.count(n.id) && in.pin == from) in.pin = to, changed = true;
      if (text != in.text) in.text = text, changed = true;
    }
    if (changed) edits.emplace_back(n.id, Graph::NodeLine(c));
  }
  ApplyEdits(model, "rename variable " + from + " to " + to, edits, -1, GraphDocs::VarsJson(g));
  if (selectedVar_ == from) selectedVar_ = to;
  return true;
}

std::string GraphEditor::NewVariable(EditorModel& model, const std::string& node, const std::string& pin, LinkSide side, float gx, float gy) {
  GraphDoc* d = Doc();
  const GraphNode* target = d ? d->graph->Find(node) : nullptr;
  if (!target || !target->raw.empty() || (side != LinkSide::In && side != LinkSide::Out)) return {};
  std::string base = pin.empty() ? "value" : pin;
  if (side == LinkSide::Out && pin == "out") base = "result";
  auto taken = [&](const std::string& n) {
    for (const GraphVarDecl& v : d->graph->vars)
      if (v.name == n) return true;
    for (const char* r : kReserved)
      if (n == r) return true;
    return d->graph->Find(n) != nullptr; // a node id would shadow it
  };
  std::string name = base;
  for (int i = 2; taken(name); ++i) name = std::format("{}{}", base, i);
  const std::string type = PinType(*target, pin, side == LinkSide::In);
  const char* vt = type == "bool" ? "bool" : type == "text" ? "string" : type == "vector" ? "vec3" : "float";
  const char* def = type == "bool" ? "false" : type == "text" ? "\"\"" : type == "vector" ? "[0,0,0]" : "0";
  std::string vars = GraphDocs::VarsJson(*d->graph);
  vars.pop_back(); // the closing }
  vars += std::format("{}{}:{{\"type\":{},\"default\":{}}}}}", vars.size() > 1 ? "," : "", Quote(name), Quote(vt), def);
  std::vector<std::pair<std::string, std::string>> edits;
  if (side == LinkSide::In) {
    GraphNode t = *target;
    auto it = std::find_if(t.in.begin(), t.in.end(), [&](const GraphNodeIn& i) { return i.pin == pin; });
    if (it == t.in.end()) {
      GraphNodeIn i;
      i.pin = pin;
      i.text = name;
      t.in.push_back(std::move(i));
    } else it->text = name;
    edits.emplace_back(node, Graph::NodeLine(t));
  } else { // a Set node that stores the value: var = name, value = this output
    GraphNode s = FreshNode("Set");
    s.x = std::round(gx);
    s.y = std::round(gy - 12);
    const Spec& ss = SpecOf(*target);
    const std::string ref = ss.out.empty() || ss.out[0] == pin ? node : node + "." + pin;
    for (GraphNodeIn& i : s.in) {
      if (i.pin == "var") i.text = name;
      if (i.pin == "value") i.text = ref;
    }
    edits.emplace_back(s.id, Graph::NodeLine(s));
    selected_ = {s.id};
  }
  ApplyEdits(model, "new variable " + name, edits, -1, vars);
  return name;
}

// ---------------- the list a dropped wire opens ----------------
void GraphEditor::OpenLinkMenu(UIContext& ui, EditorModel& model, float x, float y, const std::string& node, const std::string& pin, LinkSide side) {
  if (!Doc()) return;
  lib_ = BuildGraphNodeLibrary();
  catalog_.clear();
  const float gx = (x - viewX_ - panX) / zoom, gy = (y - viewY_ - panY) / zoom;
  linkChoices_ = LinkChoices(node, pin, side);
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  if (side == LinkSide::In) {
    items.push_back({"바로 넣기", {}, true, false, "", true});
    items.push_back({"값 직접 쓰기", [this, node, pin] {
                       const GraphNode* n = Doc() ? Doc()->graph->Find(node) : nullptr;
                       const GraphNodeIn* in = n ? n->Input(pin) : nullptr;
                       edit_ = {true, node, pin, in ? in->text : std::string()};
                       selected_ = {node};
                     }, true, false, "", false, "이 칸에 숫자나 글자, 식을 직접 씁니다. (Enter로 끝)", "직접 입력 값 숫자 상수 literal type"});
    items.push_back({"새 변수로 만들기", [this, &model, node, pin, gx, gy] { NewVariable(model, node, pin, LinkSide::In, gx, gy); }, true, false, "", false,
                     "같은 이름의 변수를 그래프에 만들고 이 칸이 그 변수를 읽게 합니다.", "변수 variable 새로 만들기 저장"});
  } else if (side == LinkSide::Out) {
    items.push_back({"바로 넣기", {}, true, false, "", true});
    items.push_back({"새 변수로 만들기", [this, &model, node, pin, gx, gy] { NewVariable(model, node, pin, LinkSide::Out, gx, gy); }, true, false, "", false,
                     "이 값을 담는 변수와, 그 변수에 넣는 Set 노드를 만듭니다.", "변수 variable 새로 만들기 저장 담기"});
  }
  items.push_back({side == LinkSide::In || side == LinkSide::Out ? "이어지는 노드" : "다음 노드", {}, true, false, "", true});
  for (const LinkChoice& c : linkChoices_) {
    LinkChoice copy = c;
    items.push_back({c.label, [this, &model, copy, node, pin, side, gx, gy] { AddLinked(model, copy, node, pin, side, gx, gy); }, true, false, "", false, c.desc, c.words + " " + c.category});
  }
  ui.OpenMenu(x, y, std::move(items), true, 340, 14);
  ui.SetMenuHint(side == LinkSide::In ? pin + "에 맞는 것만" : side == LinkSide::Out ? "이 값을 받는 것만" : side == LinkSide::ExecOut ? "이 뒤에 올 수 있는 것만" : "이 앞에 올 수 있는 것만");
  linkOpen_ = true;
  linkNode_ = node;
  linkPin_ = pin;
  linkSide_ = side;
  linkGx_ = gx;
  linkGy_ = gy;
}

// A dashed outline of a node at a place (screen units): where the hot item of the list will land.
void GraphEditor::DrawGhost(Batch2D& b, UIContext& ui, const Theme& t, float nfs) {
  auto dashed = [&](float x, float y, float w, float h, Color c) {
    const float on = 6, off = 4, th = 1.5f;
    for (float p = 0; p < w; p += on + off) {
      b.Line(x + p, y, x + std::min(p + on, w), y, th, c);
      b.Line(x + p, y + h, x + std::min(p + on, w), y + h, th, c);
    }
    for (float p = 0; p < h; p += on + off) {
      b.Line(x, y + p, x, y + std::min(p + on, h), th, c);
      b.Line(x + w, y + p, x + w, y + std::min(p + on, h), th, c);
    }
  };
  auto ghost = [&](const Entry& e, float sx, float sy, const std::string& hint) {
    const GraphNode n = FreshNode(e.op);
    ++ghosts_;
    const float w = NodeWidth(e.spec) * zoom, h = NodeHeight(e.spec, n) * zoom;
    b.Rect(sx, sy, w, h, A(t.C("fg"), 0.06f), std::max(2.f, 4.f * zoom));
    dashed(sx, sy, w, h, A(t.C("fg"), 0.75f));
    b.PushClip(sx, sy, w, h);
    ui.Text(sx + 8 * zoom, sy + 5 * zoom, nfs, A(t.C("fg"), 0.8f), e.spec.title.empty() ? e.op : e.spec.title);
    b.PopClip();
    if (!hint.empty()) ui.Text(sx, sy + h + 6, std::max(8.f, nfs - 1), t.C("fg-dim"), hint);
  };
  if (listDrag_) { // dragged out of the node list: the node under the pointer
    for (const Entry& e : Catalog())
      if (e.op == listDragOp_) {
        const GraphNode n = FreshNode(e.op);
        const float w = NodeWidth(e.spec) * zoom, h = NodeHeight(e.spec, n) * zoom;
        ghost(e, mouseX_ - w * 0.5f, mouseY_ - h * 0.5f, e.desc);
      }
    return;
  }
  if (!linkOpen_) return;
  if (!ui.MenuOpen()) { linkOpen_ = false; return; }
  const int hot = ui.MenuHot();
  if (hot < 0) return;
  const std::string label = ui.MenuLabel((size_t)hot);
  for (const LinkChoice& c : linkChoices_) {
    if (c.label != label) continue;
    for (const Entry& e : Catalog()) {
      if (e.op != c.op) continue;
      const PartKind kind = linkSide_ == LinkSide::In ? PartKind::OutDot : linkSide_ == LinkSide::Out ? PartKind::InDot : linkSide_ == LinkSide::ExecOut ? PartKind::ExecIn : PartKind::ExecOut;
      float gx, gy;
      Place(e, kind, c.pin, linkGx_, linkGy_, gx, gy);
      const float sx = viewX_ + panX + gx * zoom, sy = viewY_ + panY + gy * zoom;
      ghost(e, sx, sy, c.desc);
      const float px = viewX_ + panX + linkGx_ * zoom, py = viewY_ + panY + linkGy_ * zoom; // where the wire lands
      b.Rect(px - 4, py - 4, 8, 8, TypeColor(linkSide_ == LinkSide::In || linkSide_ == LinkSide::Out ? PinType(*Doc()->graph->Find(linkNode_), linkPin_, linkSide_ == LinkSide::In) : "exec"), 4, 1, {1, 1, 1, 0.9f});
    }
    return;
  }
}

// ---------------- the node list on the left ----------------
void GraphEditor::ToggleFavorite(const std::string& op) {
  if (!favorites_.erase(op)) favorites_.insert(op);
  listRev_ = ~0ull;
  if (favPath_.empty()) return;
  std::error_code ec;
  std::filesystem::create_directories(PathU8(favPath_).parent_path(), ec);
  std::ofstream f(PathU8(favPath_), std::ios::binary);
  for (const std::string& s : favorites_) f << s << "\n";
}

void GraphEditor::LoadFavorites(EditorModel& model) {
  favorites_.clear();
  favPath_.clear();
  if (!model.assets) return;
  favPath_ = PathToU8(PathU8(model.assets->Root()).parent_path() / ".cache" / "GraphFavorites.txt");
  std::string text;
  if (!ReadTextU8(favPath_, text)) return;
  std::stringstream ss(text);
  std::string line;
  while (std::getline(ss, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (!line.empty()) favorites_.insert(line);
  }
}

void GraphEditor::BuildListRows() {
  listRows_.clear();
  const std::vector<Entry>& cat = Catalog();
  auto header = [&](const std::string& text, const std::string& section, int count) {
    ListRow r;
    r.header = true;
    r.text = text;
    r.section = section;
    r.count = count;
    listRows_.push_back(std::move(r));
  };
  auto entry = [&](size_t i, const std::string& section) {
    ListRow r;
    r.entry = (int)i;
    r.text = cat[i].label;
    r.section = section;
    r.fav = favorites_.count(cat[i].op) > 0;
    listRows_.push_back(std::move(r));
  };
  if (!listFilter_.empty()) {
    std::vector<std::string> words;
    std::stringstream ss(Lower(listFilter_));
    for (std::string w; ss >> w;) words.push_back(w);
    std::vector<size_t> hit;
    for (size_t i = 0; i < cat.size(); ++i) {
      const std::string hay = Lower(cat[i].label + " " + cat[i].words + " " + cat[i].op);
      bool all = true;
      for (const std::string& w : words) all = all && hay.find(w) != std::string::npos;
      if (all) hit.push_back(i);
    }
    header("검색 결과", "search", (int)hit.size());
    for (size_t i : hit) entry(i, "search");
    return;
  }
  std::vector<size_t> favs;
  for (size_t i = 0; i < cat.size(); ++i)
    if (favorites_.count(cat[i].op)) favs.push_back(i);
  if (!favs.empty()) {
    header("즐겨찾기", "fav", (int)favs.size());
    if (!foldedSections_.count("fav")) for (size_t i : favs) entry(i, "fav");
  }
  if (const GraphDoc* d = Doc()) { // the nodes this graph uses most
    std::map<std::string, int> used;
    for (const GraphNode& n : d->graph->nodes)
      if (n.raw.empty() && n.op != "Note" && !IsGraphEventOp(n.op)) ++used[n.op];
    std::vector<std::pair<int, size_t>> often;
    for (size_t i = 0; i < cat.size(); ++i)
      if (auto it = used.find(cat[i].op); it != used.end() && it->second >= 2) often.push_back({it->second, i});
    std::sort(often.begin(), often.end(), [](auto& a, auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    if (often.size() > 6) often.resize(6);
    if (!often.empty()) {
      header("이 그래프에서 자주", "often", (int)often.size());
      if (!foldedSections_.count("often")) for (auto& [n, i] : often) entry(i, "often");
    }
  }
  for (const char* c : kCategories) {
    int count = 0;
    for (const Entry& e : cat) count += e.category == c;
    if (!count) continue;
    header(c, c, count);
    if (foldedSections_.count(c)) continue;
    for (size_t i = 0; i < cat.size(); ++i)
      if (cat[i].category == c) entry(i, c);
  }
}

std::vector<GraphEditor::PinRef> GraphEditor::PinsOf(const std::string& node) {
  std::vector<PinRef> out;
  const GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(node) : nullptr;
  if (!n || !n->raw.empty()) return out;
  const Spec& s = SpecOf(*n);
  for (size_t k = 0; k < s.in.size(); ++k) out.push_back({node, s.in[k], k < s.inType.size() ? s.inType[k] : "any", LinkSide::In});
  for (size_t k = 0; k < s.out.size(); ++k) out.push_back({node, s.out[k], k < s.outType.size() ? s.outType[k] : "any", LinkSide::Out});
  for (const std::string& p : s.execOut) out.push_back({node, p, "exec", LinkSide::ExecOut});
  if (s.execIn) out.push_back({node, "", "exec", LinkSide::ExecIn});
  return out;
}

std::vector<std::string> GraphEditor::ListOps() {
  BuildListRows();
  std::vector<std::string> out;
  for (const ListRow& r : listRows_)
    if (r.entry >= 0) out.push_back(catalog_[(size_t)r.entry].op);
  return out;
}

bool GraphEditor::ListRowPos(const std::string& op, float& x, float& y) const {
  for (size_t i = 0; i < listRows_.size() && i < listRects_.size(); ++i)
    if (listRows_[i].entry >= 0 && listRects_[i].w > 0 && catalog_[(size_t)listRows_[i].entry].op == op) {
      x = listRects_[i].x + listRects_[i].w * 0.5f;
      y = listRects_[i].y + listRects_[i].h * 0.5f;
      return true;
    }
  return false;
}

void GraphEditor::BuildOverviewRows() { // GX-3: "개요": the events (with how many nodes each starts) and the variables
  listRows_.clear();
  const GraphDoc* d = Doc();
  if (!d) return;
  auto header = [&](const char* text, const char* section) {
    ListRow h;
    h.header = true;
    h.text = text;
    h.section = section;
    listRows_.push_back(std::move(h));
  };
  bool events = false, vars = false, functions = false;
  auto functionRows = [&] {
    if (functions) return;
    functions = true;
    header("함수", "fn");
    for (const GraphFunctionDecl& f : d->graph->functions) {
      ListRow r;
      r.text = f.name;
      r.kind = "fn";
      r.detail = std::format("{} → {}", f.in.size(), f.out.size());
      listRows_.push_back(std::move(r));
    }
  };
  for (const OverviewRow& o : GraphOverview(*d->graph)) {
    if (o.kind == "event" && !events) events = true, header("이벤트", "ev");
    if (o.kind == "var" && !vars) {
      if (!events) events = true, header("이벤트", "ev");
      functionRows();
      vars = true, header("변수", "var");
    }
    ListRow r;
    r.text = o.title;
    r.detail = o.detail;
    r.kind = o.kind;
    r.node = o.node;
    r.count = o.count;
    listRows_.push_back(std::move(r));
  }
  if (!events) header("이벤트", "ev"); // both headers always: their "+" is how the first one is made
  functionRows();
  if (!vars) header("변수", "var");
}

bool GraphEditor::OverviewRowPos(const std::string& kind, const std::string& title, float& x, float& y) const {
  for (size_t i = 0; i < listRows_.size() && i < listRects_.size(); ++i)
    if (listRows_[i].kind == kind && listRows_[i].text == title && listRects_[i].w > 0) {
      x = listRects_[i].x + listRects_[i].w * 0.5f;
      y = listRects_[i].y + listRects_[i].h * 0.5f;
      return true;
    }
  return false;
}

namespace {
constexpr float kListTab = 24;
}

void GraphEditor::DrawList(Batch2D& b, UIContext& ui, const Theme& t, const Widget& w) {
  listRects_.clear();
  if (!listOpen) return;
  const float fs = t.FontSize("label", 12);
  const float x = listX_, y = listY_, pw = listW_, ph = listH_;
  b.Rect(x, y, pw, ph, t.C("panel"));
  b.Rect(x + pw - 1, y, 1, ph, t.C("line"));
  for (int k = 0; k < 2; ++k) { // the tabs: 내 그래프 (listMode 1) / 노드 목록 (listMode 0)
    const char* label = k == 0 ? "내 그래프" : "노드 목록";
    const int mode = 1 - k;
    const float tw = (pw - 1) * 0.5f, tx = x + (float)k * tw;
    if (listMode == mode) {
      b.Rect(tx, y, tw, kListTab, A(t.C("fg"), 0.06f));
      b.Rect(tx, y + kListTab - 2, tw, 2, t.C("focus"));
    }
    ui.Text(tx + (tw - ui.Measure(fs, label)) * 0.5f, y + (kListTab - fs) * 0.5f - 1, fs, listMode == mode ? t.C("fg") : t.C("fg-dim"), label);
  }
  b.Rect(x, y + kListTab - 1, pw - 1, 1, t.C("line"));
  float head = kListTab;
  if (listMode == 0) {
    BuildListRows();
    const float sy = y + kListTab;
    b.Rect(x + 6, sy + 4, pw - 12, kSearchH - 6, t.C("sunk"), 3, 1, listFocus_ ? t.C("focus") : t.C("line-input"));
    const bool empty = listFilter_.empty();
    ui.Text(x + 12, sy + 4 + (kSearchH - 6 - fs) * 0.5f - 1, fs, empty ? t.C("fg-faint") : t.C("fg"), empty ? "노드 검색…" : listFilter_);
    head += kSearchH;
  } else BuildOverviewRows();
  const float top = y + head + 2, bottom = y + ph;
  const float total = (float)listRows_.size() * kListRow, maxScroll = std::max(0.f, total - (bottom - top));
  listScroll_ = std::clamp(listScroll_, 0.f, maxScroll);
  listRects_.assign(listRows_.size(), {0, 0, 0, 0});
  b.PushClip(x, top, pw - 1, bottom - top);
  for (size_t i = 0; i < listRows_.size(); ++i) {
    const float ry = top + (float)i * kListRow - listScroll_;
    if (ry + kListRow < top || ry > bottom) continue;
    const ListRow& r = listRows_[i];
    listRects_[i] = {x, ry, pw - 1, kListRow};
    const bool hot = In(mouseX_, mouseY_, x, ry, pw - 1, kListRow) && ry >= top && ry + kListRow <= bottom + 1;
    if (r.header) {
      b.Rect(x, ry, pw - 1, kListRow, A(t.C("fg"), 0.05f));
      const bool folded = foldedSections_.count(r.section) > 0;
      const bool plain = listMode == 1 || r.section == "search";
      ui.Text(x + 8, ry + (kListRow - fs) * 0.5f - 1, fs - 1, t.C("fg-dim"),
              listMode == 1 ? r.text : plain ? std::format("{}  ({})", r.text, r.count) : std::format("{} {}  ({})", folded ? "+" : "−", r.text, r.count));
      if (listMode == 1) { // "+": a new event or variable
        const bool over = hot && mouseX_ >= x + pw - 30;
        if (over) b.Rect(x + pw - 28, ry + 2, 22, kListRow - 4, t.C("raise-hover"), 3);
        ui.Text(x + pw - 21, ry + (kListRow - fs) * 0.5f - 2, fs + 1, over ? t.C("fg") : t.C("fg-dim"), "+");
      }
      continue;
    }
    if (hot) b.Rect(x + 2, ry, pw - 5, kListRow, t.C("raise-hover"), 3);
    if (listMode == 1) { // an event or a variable: its name, and at the right the node count / the default value
      b.PushClip(x + 8, ry, pw - 14, kListRow);
      const float dw = ui.Measure(fs - 1, r.detail);
      ui.Text(x + 12, ry + (kListRow - fs) * 0.5f - 1, fs, t.C("fg"), r.text);
      ui.Text(x + pw - 14 - dw, ry + (kListRow - fs) * 0.5f - 1, fs - 1, t.C("fg-dim"), r.detail);
      b.PopClip();
      continue;
    }
    const bool star = r.fav;
    ui.Text(x + 8, ry + (kListRow - fs) * 0.5f - 1, fs, star ? t.C("selection") : hot ? t.C("fg-dim") : t.C("fg-faint"), star ? "★" : "☆");
    b.PushClip(x + 24, ry, pw - 30, kListRow);
    ui.Text(x + 26, ry + (kListRow - fs) * 0.5f - 1, fs, t.C("fg"), r.text);
    b.PopClip();
  }
  b.PopClip();
  if (maxScroll > 0) { // a thin scroll bar
    const float th = std::max(20.f, (bottom - top) * (bottom - top) / total), ty = top + (bottom - top - th) * (listScroll_ / maxScroll);
    b.Rect(x + pw - 5, ty, 3, th, A(t.C("fg"), 0.25f), 1.5f);
  }
  (void)w;
}

void GraphEditor::OpenEventMenu(UIContext& ui, EditorModel& model, float x, float y) {
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  for (const Entry& e : Catalog()) {
    if (!IsGraphEventOp(e.op)) continue;
    const std::string op = e.op;
    items.push_back({e.label, [this, &model, op] { // under what is there already
                       float gy = 0;
                       if (const GraphDoc* d = Doc())
                         for (const GraphNode& n : d->graph->nodes) gy = std::max(gy, n.y + 160);
                       const std::string id = AddNode(model, op, 0, gy);
                       FocusNode(model, doc_, id);
                     }, true, false, "", false, e.desc, e.words});
  }
  ui.OpenMenu(x, y, std::move(items), true, 280, 12);
}

bool GraphEditor::ListEvent(const InputEvent& e, const Widget& view, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  if (!listOpen || !Doc()) return false;
  const bool mouse = e.type == T::MouseDown || e.type == T::MouseUp || e.type == T::MouseMove || e.type == T::Wheel;
  const bool inPanel = In(e.x, e.y, listX_, listY_, listW_, listH_);
  const float head = kListTab + (listMode == 0 ? kSearchH : 0.f);
  auto rowAt = [&](float x, float y) {
    for (size_t i = 0; i < listRects_.size(); ++i)
      if (listRects_[i].w > 0 && In(x, y, listRects_[i].x, listRects_[i].y, listRects_[i].w, listRects_[i].h) && y >= listY_ + head + 2) return (int)i;
    return -1;
  };
  if (!mouse) {
    if (!listFocus_ || listMode != 0) return false;
    if (e.type == T::Text) { listFilter_ += e.text; listScroll_ = 0; return true; }
    if (e.type == T::KeyDown) {
      if (e.key == Key::Backspace) {
        while (!listFilter_.empty() && ((unsigned char)listFilter_.back() & 0xC0) == 0x80) listFilter_.pop_back();
        if (!listFilter_.empty()) listFilter_.pop_back();
        return true;
      }
      if (e.key == Key::Escape) { if (listFilter_.empty()) listFocus_ = false; listFilter_.clear(); return true; }
      if (e.key == Key::Enter) { // the first result is added in the middle of the view
        for (const ListRow& r : listRows_)
          if (r.entry >= 0) {
            AddNode(model, catalog_[(size_t)r.entry].op, std::round((viewW_ * 0.5f - panX) / zoom - 90), std::round((viewH_ * 0.5f - panY) / zoom - 30));
            break;
          }
        return true;
      }
      if (e.key == Key::V && e.ctrl) {
        std::string c = ui.Clipboard();
        if (const size_t nl = c.find_first_of("\r\n"); nl != std::string::npos) c.resize(nl);
        listFilter_ += c;
        return true;
      }
      return !e.ctrl; // typing stays here
    }
    return false;
  }
  if (!varDrag_.empty() && e.type == T::MouseUp) { // a variable let go on the canvas
    const std::string name = varDrag_;
    varDrag_.clear();
    if (e.button == 1 && In(e.x, e.y, viewX_, viewY_, viewW_, viewH_)) OpenVariableMenu(ui, model, name, e.x, e.y);
    return true;
  }
  if (e.type == T::MouseMove) {
    if (listPress_ >= 0 && !listDrag_ && std::hypot(e.x - downX_, e.y - downY_) > 5) {
      listDrag_ = true;
      listDragOp_ = catalog_[(size_t)listRows_[(size_t)listPress_].entry].op;
    }
    mouseX_ = e.x;
    mouseY_ = e.y;
    return listPress_ >= 0 || !varDrag_.empty();
  }
  if (e.type == T::MouseUp && listPress_ >= 0) {
    const int row = listPress_;
    const bool dragged = listDrag_;
    const std::string op = listDragOp_;
    listPress_ = -1;
    listDrag_ = false;
    listDragOp_.clear();
    if (e.button != 1 || row >= (int)listRows_.size() || listRows_[(size_t)row].entry < 0) return true;
    const std::string& opName = catalog_[(size_t)listRows_[(size_t)row].entry].op;
    if (dragged) {
      if (e.x >= viewX_ && e.y >= viewY_ && e.x < viewX_ + viewW_ && e.y < viewY_ + viewH_) {
        const Entry* en = nullptr;
        for (const Entry& c : catalog_)
          if (c.op == op) en = &c;
        const GraphNode n = FreshNode(op);
        const float w = en ? NodeWidth(en->spec) : kNodeW, h = en ? NodeHeight(en->spec, n) : 80.f;
        AddNode(model, op, std::round((e.x - viewX_ - panX) / zoom - w * 0.5f), std::round((e.y - viewY_ - panY) / zoom - h * 0.5f));
      }
    } else { // a click: in the middle of the view, a little to the side of the last one
      static int shift = 0;
      shift = (shift + 1) % 6;
      AddNode(model, opName, std::round((viewW_ * 0.5f - panX) / zoom - 90 + shift * 24), std::round((viewH_ * 0.5f - panY) / zoom - 30 + shift * 24));
    }
    return true;
  }
  if (!inPanel) {
    if (e.type == T::MouseDown) listFocus_ = false;
    return false;
  }
  if (drag_ != Drag::None) return false;
  if (e.type == T::Wheel) {
    listScroll_ -= e.wheel * kListRow * 2;
    return true;
  }
  if (e.type == T::MouseDown && e.button == 1) {
    downX_ = e.x;
    downY_ = e.y;
    if (e.y < listY_ + kListTab) { // the tabs
      listMode = e.x < listX_ + listW_ * 0.5f ? 1 : 0;
      listScroll_ = 0;
      listFocus_ = false;
      return true;
    }
    if (listMode == 0 && e.y < listY_ + head) { listFocus_ = true; return true; }
    listFocus_ = false;
    const int row = rowAt(e.x, e.y);
    if (row < 0) return true;
    const ListRow& r = listRows_[(size_t)row];
    if (r.header) {
      if (listMode == 0 && !foldedSections_.erase(r.section)) foldedSections_.insert(r.section);
      else if (listMode == 1 && e.x >= listX_ + listW_ - 30) {
        if (r.section == "ev") OpenEventMenu(ui, model, e.x, e.y);
        else if (r.section == "fn") CreateFunction(model);
        else AddVariable(model);
      }
      return true;
    }
    if (listMode == 1) { // the overview: an event shows its node, a variable selects the nodes that use it
      if (r.kind == "fn") EnterFunction(r.text);
      else if (r.kind == "event") FocusNode(model, doc_, r.node);
      else if (const GraphDoc* d = Doc()) {
        selectedVar_ = r.text; // its type and value show in Details; dragged onto the canvas: Get / Set
        varDrag_ = r.text;
        selected_.clear();
        for (const GraphNode& n : d->graph->nodes)
          for (const GraphNodeIn& in : n.in) {
            std::vector<std::string> names;
            in.expr.Names(names);
            if (std::find(names.begin(), names.end(), r.text) != names.end() || (n.op == "Set" && in.pin == "var" && in.text == r.text)) selected_.insert(n.id);
          }
      }
      return true;
    }
    if (e.x < listX_ + 24) { ToggleFavorite(catalog_[(size_t)r.entry].op); return true; }
    listPress_ = row;
    return true;
  }
  (void)view;
  return e.type == T::MouseDown || e.type == T::MouseUp; // other buttons on the panel do nothing
}

bool GraphEditor::ChangeOp(EditorModel& model, const std::string& id, const std::string& op) {
  GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(id) : nullptr;
  if (!n || !n->raw.empty() || n->op == op || !FindGraphOp(op)) return false;
  GraphNode c = *n;
  c.op = op;
  ApplyEdits(model, std::format("{} -> {}", id, op), {{id, Graph::NodeLine(c)}});
  return true;
}

// ---------------- the small map ----------------
GraphEditor::MiniMap GraphEditor::Mini() const {
  MiniMap m;
  const GraphDoc* d = Doc();
  if (!d || d->graph->nodes.empty() || viewW_ < 240 || viewH_ < 150) return m;
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
  for (const GraphNode& n : d->graph->nodes) {
    if (n.fn != fn_) continue;
    float w = kNodeW, h = 80;
    if (n.op == "Note") NoteSize(n, w, h);
    x0 = std::min(x0, n.x);
    y0 = std::min(y0, n.y);
    x1 = std::max(x1, n.x + w);
    y1 = std::max(y1, n.y + h);
  }
  const float vx0 = -panX / zoom, vy0 = -panY / zoom, vx1 = vx0 + viewW_ / zoom, vy1 = vy0 + viewH_ / zoom; // the visible part, graph units
  x0 = std::min(x0, vx0); y0 = std::min(y0, vy0); x1 = std::max(x1, vx1); y1 = std::max(y1, vy1);
  m.w = viewW_ < 420 ? 104.f : 150.f; // a small view gets a smaller map
  m.h = m.w * 0.66f;
  m.x = viewX_ + viewW_ - m.w - 10;
  m.y = viewY_ + viewH_ - m.h - 10;
  const float pad = 6;
  m.sc = std::min((m.w - 2 * pad) / std::max(x1 - x0, 1.f), (m.h - 2 * pad) / std::max(y1 - y0, 1.f));
  m.ox = m.x + pad + ((m.w - 2 * pad) - (x1 - x0) * m.sc) * 0.5f - x0 * m.sc;
  m.oy = m.y + pad + ((m.h - 2 * pad) - (y1 - y0) * m.sc) * 0.5f - y0 * m.sc;
  m.on = true;
  return m;
}

bool GraphEditor::MinimapRect(float& x, float& y, float& w, float& h) const {
  const MiniMap m = Mini();
  x = m.x; y = m.y; w = m.w; h = m.h;
  return m.on;
}

bool GraphEditor::MinimapClickPoint(const std::string& node, float& x, float& y) const {
  const MiniMap m = Mini();
  const GraphDoc* d = Doc();
  const GraphNode* n = d && m.on ? d->graph->Find(node) : nullptr;
  if (!n) return false;
  x = m.ox + (n->x + kNodeW * 0.5f) * m.sc;
  y = m.oy + (n->y + 20) * m.sc;
  return true;
}

void GraphEditor::MinimapPan(float mx, float my) { // the map point under the pointer comes to the middle of the view
  const MiniMap m = Mini();
  if (!m.on) return;
  const float gx = (mx - m.ox) / m.sc, gy = (my - m.oy) / m.sc;
  panX = viewW_ * 0.5f - gx * zoom;
  panY = viewH_ * 0.5f - gy * zoom;
}

void GraphEditor::DrawMinimap(Batch2D& b, UIContext& ui, const Theme& t) {
  mmNodes_ = 0;
  const MiniMap m = Mini();
  if (!m.on) return;
  (void)ui;
  b.Rect(m.x, m.y, m.w, m.h, A(t.C("win"), 0.92f), 4, 1, t.C("line"));
  const GraphDoc* d = Doc();
  b.PushClip(m.x + 1, m.y + 1, m.w - 2, m.h - 2);
  for (const GraphNode& n : d->graph->nodes) {
    if (n.fn != fn_) continue;
    float w = kNodeW, h = 80;
    if (n.op == "Note") NoteSize(n, w, h);
    else if (auto it = specs_.find(n.id); it != specs_.end()) { w = NodeWidth(it->second); h = NodeHeight(it->second, n); }
    const bool sel = selected_.count(n.id) > 0;
    const Color c = n.op == "Note" ? A(t.C("fg"), 0.10f) : sel ? Color{1, 1, 1, 0.95f} : A(t.C("fg"), 0.45f);
    b.Rect(m.ox + n.x * m.sc, m.oy + n.y * m.sc, std::max(2.f, w * m.sc), std::max(2.f, h * m.sc), c, 1);
    ++mmNodes_;
  }
  const float vx0 = -panX / zoom, vy0 = -panY / zoom;
  b.Rect(m.ox + vx0 * m.sc, m.oy + vy0 * m.sc, viewW_ / zoom * m.sc, viewH_ / zoom * m.sc, {0, 0, 0, 0}, 0, 1.5f, t.C("fg"));
  b.PopClip();
}

} // namespace bdg
