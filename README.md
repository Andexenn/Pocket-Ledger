# PocketLedger

**Ledger core C++17 + 11 lab khái niệm + Mini-SIP diagnostic server.**
Không frontend, không 11 HTTP endpoint. Mỗi khái niệm C++ được kiểm chứng bằng
unit test và in số đo ra terminal. Drogon giữ đúng 4 endpoint CRUD để ôn
plugin/advice; Boost.Asio là nơi học framing, call flow RFC 3261, state machine
và timeout.

- **Nhỏ thật:** 2 static lib (`core`, `sip`), 2 test, 1 bench, 2 server tuỳ chọn.
- **Trung thực:** số đo in ra từ máy đang chạy, không bịa latency/throughput.
- **Cổng chất lượng:** preset `no-deps` build + test được trên máy không có
  Drogon/Boost.

---

## 1. Phạm vi

**Làm**

- Ledger core: account, transaction, summary theo category/tháng, transfer.
- 11 module khái niệm, mỗi module **một unit test**; concept nào đo được thì
  thêm **một dòng benchmark**.
- Drogon: 4 endpoint CRUD + `LedgerPlugin` + 2 advice (RequestId, Timing).
- `pocketledger_asio`: Mini-SIP TCP + UDP — call flow đúng RFC 3261
  (`INVITE → 100 → 180 → 200 → ACK`), framing theo `Content-Length`, dialog key
  theo Call-ID + 2 tag, retransmit 2xx tới khi ACK, `487` cho CANCEL, timeout
  sweeper, trace theo dialog.
- Script Bash: call flow, malformed, split/sticky packet, slowloris, retransmit
  2xx, CANCEL 487, dropped packet, burst.
- GDB practice target; ASan/UBSan; TSan cho phần concurrency.

**Không làm**

- Frontend, Chart.js, CORS filter, 11 lab endpoint.
- DB thật, auth, Redis, message queue, microservices.
- Bịa số liệu latency/throughput.

---

## 2. Domain

```
Account (ví)                 Transaction (giao dịch)
-----------                  ------------------------
id, name, balance            id, accountId, category,
                             amount, timestamp, note
```

`Money` là `std::int64_t` đơn vị cent — không dùng `double` cho tiền.
`Money` có toán tử cộng/so sánh và không cộng được với `int` trần: strong type
rẻ, chặn cả một lớp bug trước khi bug xảy ra.

Domain thứ hai là SIP thu nhỏ (parse + state machine ở `pocketledger_sip`,
socket ở `pocketledger_asio`):

```
Session
-------
dialog: callId + fromTag + toTag
state: Init -> Ringing -> Accepted -> Established -> Terminated
acked, lastSeen, retransmit timer
```

---

## 3. Kiến trúc

Mục tiêu: **mỗi khái niệm C++ sống trong một module sâu, kiểm chứng được qua
unit test**, còn HTTP/SIP chỉ là adapter mỏng.

```
        ┌──────────────────────┐        ┌───────────────────────────┐
        │ pocketledger_http     │        │ pocketledger_asio         │
        │ Drogon, 4 endpoint    │        │ Mini-SIP TCP + UDP        │
        │ plugin + 2 advice     │        │ socket + timer + signal   │
        └──────────┬───────────┘        └────────────┬──────────────┘
                   │ kiểu C++ thuần                  │ sip::parse, SessionManager
        ┌──────────▼─────────────────────────────────▼──────────────┐
        │ pocketledger_core — STL only, không Drogon, không Boost    │
        │   LedgerService    use case + khoá (thread-safe)           │
        │   domain           Account, Transaction, Money, Error      │
        │   store            IAccountStore/ITransactionStore         │
        │   core             HashTable, TransactionIndex, Aggregator,│
        │                    ScopedTimer, LiveCounter, Tracker       │
        └────────────────────────────────────────────────────────────┘
                   ▲                                   ▲
        ┌──────────┴───────────┐            ┌──────────┴───────────┐
        │ pocketledger_tests   │            │ pocketledger_bench   │
        │ 11 concept tests     │            │ bảng số đo terminal  │
        └──────────────────────┘            └──────────────────────┘
```

`pocketledger_sip` (parse + state machine) là static lib riêng giữa
`pocketledger_asio` và `pocketledger_core`: không socket, nên test framing và
timeout chạy được ở `no-deps`.

**Ba luật**

1. **Kiểu HTTP/SIP không đi qua seam.** `HttpRequestPtr`, `Json::Value`,
   `asio::ip::tcp::socket` chỉ sống trong adapter của nó. `pocketledger_core`
   không include Drogon/Boost → preset `no-deps` build và test được core. Cổng
   `no-deps` vì thế **chính là kiểm tra kiến trúc**.
2. **Adapter mỏng là đúng.** HTTP handler chỉ: đọc request → `codec::parse_*` →
   gọi `LedgerService` → `envelope::respond`. SIP handler chỉ: đọc bytes →
   `sip::parse` → `SessionManager` → ghi response.
3. **Chỉ seam nào thật sự có thứ thay đổi mới là `virtual`.** `LedgerService` là
   class cụ thể, test bằng store thật. Chỉ store là interface, vì có hai adapter
   thật: `MemoryStore` và `InstrumentedStore` (decorator đếm lời gọi cho lab).

### 3.1 Core — interface các module

```cpp
// domain/error.hpp — C++17 chưa có std::expected
struct Error { ErrorCode code; std::string message; };
template <class T> using Result = std::variant<T, Error>;
using Status = std::optional<Error>;
```

```cpp
// app/ledger_service.hpp
class LedgerService {
  public:
    LedgerService(std::unique_ptr<IAccountStore>,
                  std::unique_ptr<ITransactionStore>);

    Result<Account>      openAccount(const NewAccount&);
    std::vector<Account> accounts() const;
    Result<Account>      account(const AccountId&) const;

    Result<Transaction>  record(const NewTransaction&);
    std::vector<Transaction> transactions(const TransactionFilter&) const;
    Status               discard(const TransactionId&);

    Result<Transfer>     transfer(const AccountId& from,
                                  const AccountId& to, Money amount);
    Summary              summary(GroupBy by) const;

  private:
    mutable std::shared_mutex mu_;            // đọc shared, ghi unique
    std::unique_ptr<IAccountStore> accounts_;
    std::unique_ptr<ITransactionStore> transactions_;
};
```

```cpp
// store/store.hpp — interface hẹp, không template CRUD
class ITransactionStore {
  public:
    virtual ~ITransactionStore() = default;   // base dtor phải virtual
    virtual void insert(const Transaction&) = 0;
    virtual bool erase(const TransactionId&) = 0;
    virtual std::optional<Transaction> find(const TransactionId&) const = 0;
    virtual std::vector<Transaction> all() const = 0;
};
```

| Module | Interface (nhỏ) | Giấu bên trong | Kiểm chứng |
|---|---|---|---|
| `LedgerService` | 8 use case, `Result<T>`/`Status` | khoá, thứ tự kiểm tra số dư | `test_core` |
| `Aggregator` | `aggregate(range) -> Summary`, `sumIf(range, pred)` | map vs unordered_map, `array<Money,12>` | test + bench |
| `HashTable<K,V>` | `insert / find / erase / loadFactor / dump` | hash, chaining, rehash | test + `/bench` |
| `TransactionIndex` | `add / get / remove / contains / buckets` | `HashTable` của chính mình | test + bench |
| `IStore` + `MemoryStore` | 4 hàm | `unordered_map`, `unique_ptr` | test |
| `ScopedTimer` | ctor/dtor, `elapsedUs()` | `steady_clock` | test + bench |
| `LiveCounter` | `alive()`, `created()`, `destroyed()` | `atomic` | test |
| `Tracker` | `events()`, `clear()` | ghi lại ctor/copy/dtor theo thứ tự | test |

**Bỏ `IRepository<T>`.** Generic CRUD (`findAll/findById/insert/update/remove`)
là interface rộng, mỗi hàm chỉ forward xuống container — shallow. Ở đây chỉ có
đúng hai entity, generic hoá không thêm leverage mà làm seam rộng ra; và CRUD
chung không diễn tả được truy vấn thật (lọc theo category/tháng), nên service
lại phải tự lọc — logic domain rò ra ngoài.

### 3.2 Drogon — đúng 4 endpoint, đủ để bảo vệ đồ án

Giữ lại phần đáng học, bỏ phần trang trí:

| Giữ | Vì sao |
|---|---|
| `LedgerPlugin` | composition root; controller/filter/plugin là singleton nên không inject qua ctor |
| `registerPreRoutingAdvice` | sinh request id, không chặn |
| `registerPostHandlingAdvice` | đo `elapsedUs`, chỉ đây mới có response |
| 4 endpoint CRUD | đủ để nói về `HttpController`, `METHOD_ADD`, ownership callback |

Bỏ: static SPA, Chart.js, CORS preflight, 11 lab controller, `X-Request-Id`
response advice (không cần khi không có frontend).

Controller là singleton dùng chung mọi IO thread → **không** giữ state request
trong member; state per-request nằm ở `req->attributes()`; service lấy qua
`app().getPlugin<LedgerPlugin>()`. Handler chạy trên IO thread nên phải nhẹ;
việc nặng đẩy sang thread riêng rồi gọi `callback` từ đó.

### 3.3 Mini-SIP — phần ăn điểm

Một server TCP + UDP, không phải SIP stack thật, nhưng **call flow và
transaction semantics phải đúng RFC 3261** — vì câu hỏi phỏng vấn IMS luôn bắt
đầu bằng "vẽ call flow".

**Bản tin** (text, header kiểu SIP, kết thúc header bằng CRLF CRLF):

```
INVITE sip:bob@127.0.0.1 SIP/2.0
Via: SIP/2.0/UDP 127.0.0.1:5070;branch=z9hG4bK-1
From: <sip:alice@127.0.0.1>;tag=a1
To: <sip:bob@127.0.0.1>
Call-ID: call-42
CSeq: 1 INVITE
Content-Length: 0

```

Trường bắt buộc: `Call-ID`, `CSeq`, `From`, `To`, `Content-Length`.
Thiếu hoặc sai → `400 Bad Request`, không crash, không giữ state.

**Call flow (đúng thứ tự, không được tắt bước)**

```
UAC                              UAS (pocketledger_asio)
 │  INVITE ───────────────────────▶ │  INIT
 │ ◀──────────────── 100 Trying     │
 │ ◀──────────────── 180 Ringing    │  RINGING   (+ To-tag)
 │ ◀──────────────── 200 OK         │  ACCEPTED  (+ To-tag, bắt đầu retransmit)
 │  ACK ──────────────────────────▶ │  ESTABLISHED
 │  BYE ──────────────────────────▶ │  TERMINATED
 │ ◀──────────────── 200 OK         │
```

- `200 OK` là **final response cho INVITE**, do UAS tự sinh sau `--ring-delay`
  ms (mô phỏng bắt máy). Không có 200 OK thì ACK không có gì để xác nhận —
  đây là lỗi bị bắt nhanh nhất khi vẽ call flow.
- **ACK không bao giờ có response**, kể cả khi lạc state: hấp thụ im lặng.
  Trả 481 cho ACK là tự bắn vào chân.
- **CANCEL khi còn RINGING**: trả `200 OK` cho **CANCEL**, đồng thời gửi
  `487 Request Terminated` cho **INVITE transaction**; UAC phải ACK cái 487.
  Đây là chỗ chứng minh hiểu **transaction ≠ dialog**.
- **CANCEL sau khi đã gửi 200 OK** → `481` (không còn gì để huỷ).
- **re-INVITE** (INVITE thứ hai trên dialog đang sống, RFC 3261 §14) là hợp lệ:
  trả `200 OK`, giữ nguyên state, refresh `lastSeen`. Trả 481 ở đây là nói dối
  protocol. Tiện thể nói được RFC 4028 session timer.
- **BYE trên early dialog**: caller được gửi (RFC 3261 §15), callee thì không.
  Ta chỉ nhận BYE từ caller nên hợp lệ.
- Response echo nguyên văn `Via`, `From`, `Call-ID`, `CSeq`; `To` echo và
  **thêm tag** cho 180/200. `Content-Length` luôn có.

**Dialog key thật:** `Call-ID + from-tag + to-tag`, không phải `Call-ID` trần.
`SessionManager` khoá bằng `DialogId{callId, fromTag, toTag}`; trước khi có
to-tag thì tra theo `(callId, fromTag)` rồi UAS sinh tag. Hệ quả đáng nói: cùng
`Call-ID` nhưng khác `from-tag` là **hai dialog** (forking), không phải một.

**Retransmission 2xx (Timer G/H)**

`200 OK` không được transaction layer bảo vệ: chính TU phải retransmit cho tới
khi nhận ACK, lịch `T1, 2·T1, 4·T1…` (T1 = 500 ms), dừng khi ACK tới hoặc hết
`64·T1`. Mỗi session `ACCEPTED` giữ sẵn bytes của 200 OK + một `steady_timer`;
ACK tới thì cancel. Đây là lý do phải có state `ACCEPTED` chứ không nhảy thẳng
RINGING → ESTABLISHED. (Timer G/H là của transaction layer cho final response
**không phải 2xx**; 2xx là ngoại lệ do TU retransmit — nói đúng chỗ này là ăn
điểm.)

**State machine**

| Nhận | State hiện tại | Chuyển | Trả lời |
|---|---|---|---|
| `INVITE` | không có, hoặc đã `Terminated` | Init → Ringing → Accepted | `100 Trying`, `180 Ringing`, `200 OK` |
| `INVITE` (re-INVITE) | Accepted / Established | giữ nguyên, refresh | `200 OK` |
| `ACK` | Accepted | → Established | **không bao giờ** |
| `ACK` | mọi state khác (kể cả lạc) | giữ nguyên | **không bao giờ** |
| `BYE` | Ringing (caller) / Accepted / Established | → Terminated | `200 OK` |
| `CANCEL` | Ringing | → Terminated | `200 OK` + `487` cho INVITE |
| `CANCEL` | Accepted / Established | giữ nguyên | `481` (đã final response) |
| `OPTIONS` | bất kỳ | giữ nguyên, refresh `lastSeen` | `200 OK` + `sessions= active= handled= rejected=` |
| lệnh sai state (trừ ACK) | bất kỳ | giữ nguyên | `481 Call/Transaction Does Not Exist` |

**Framing**

- UDP: một datagram = một bản tin. Datagram rỗng hoặc thiếu header → 400.
- TCP: dữ liệu đến theo dòng byte, có thể **dính gói** hoặc **rách gói**.
  Mỗi connection giữ một buffer; đọc header tới `\r\n\r\n`, parse
  `Content-Length: N`, rồi chờ đủ `N` byte body mới xử lý. Thừa byte thì để
  lại buffer cho bản tin kế tiếp.
- **Trần cứng:** header 8 KiB, body 64 KiB, và **idle timeout per connection**
  (`--conn-idle`, mặc định 30 s). Không có hai thứ này là slowloris: client nhỏ
  giọt byte, không bao giờ gửi `\r\n\r\n`, buffer phình tới chết. Đây là vector
  DoS có thật, không phải lý thuyết.
- **Lifetime:** parser trả `string_view` vào buffer; chỉ dùng trong lúc xử lý
  rồi mới `erase`. Không giữ view sau `erase`.
- `Content-Length` âm, không phải số, hoặc > 64 KiB → 400, đóng connection (TCP).

**Session store, concurrency, sweeper**

- `std::unordered_map<DialogId, Session>` + `std::shared_mutex` (đọc
  `shared_lock`, ghi `unique_lock`).
- `--threads N` chạy N vòng `io_context`. Mỗi connection bind vào một
  `asio::strand`: read, write và timer đều đi qua strand nên không có hai
  handler nào chạm socket cùng lúc. Write queue riêng (một `async_write`
  outstanding), vì sweeper hoặc thread khác cũng có thể muốn ghi.
- Sweeper chạy mỗi giây trên `io_context` (không thread riêng): session
  `TERMINATED` được **giữ thêm `--linger`** (mặc định 32 s = `64·T1`) để hấp thụ
  retransmission rồi mới xoá; session active idle quá `--timeout` cũng bị dọn.
  Giữ terminated không phải cleanup lười — đó là transaction state có chủ đích.
  (Timer J đúng là timer của non-INVITE server transaction; INVITE server
  transaction dùng Timer I = `T4`. 32 s ở đây là mốc `64·T1` thực dụng; nói được
  khác biệt này là điểm cộng.)

**Trace:** mỗi chuyển state một dòng, đủ để `grep` theo cuộc gọi:

```
[call-42|a1|srv-7] INVITE  -> RINGING      from=<sip:alice@...> to=<sip:bob@...>
[call-42|a1|srv-7] 200 OK  -> ACCEPTED     retransmit T1=500ms
[call-42|a1|srv-7] ACK     -> ESTABLISHED
[call-42|a1|srv-7] CANCEL  -> 200 + 487 (INVITE transaction)
[call-42|a1|srv-7] BYE     -> TERMINATED   durationMs=1532
[call-42|a1|srv-7] lingered 32s (Timer J) then swept
```

**Stretch: REGISTER** — `REGISTER → 200 OK` với contact binding + `expires`
trong memory. CSCF bắt đầu từ registration (S-CSCF/HSS); có REGISTER là demo
được cả registration flow, không chỉ call flow.

**Vì sao là "diagnostic tool" chứ không phải chat server:** nó trả lời được
những câu JD CSCF hay hỏi — vẽ call flow, ACK có response không, CANCEL khác
BYE ở đâu, vì sao 2xx phải retransmit, dialog key là gì, bản tin rách thì sao,
session mồ côi thì sao — và mỗi câu có script + log chứng minh.

---

## 4. API

**HTTP — đúng 4 route, không hơn**

```
GET    /api/health               { ok, uptimeS }
POST   /api/accounts             { name, balance }   -> 201
GET    /api/accounts/:id                              -> 200 | 404
POST   /api/transactions         { accountId, category, amount, note } -> 201
```

Envelope: `{ "ok": true, "data": {}, "meta": { "elapsedUs": 12, "requestId": "..." } }`.
Lỗi domain map tại một chỗ: `NotFound|UnknownAccount -> 404`,
`InvalidAmount|InvalidState|SameAccount -> 400`, `InsufficientFunds -> 409`.

**SIP — không phải HTTP**

```
TCP <port 5070> | UDP <port 5071>
INVITE -> 100 Trying, 180 Ringing, 200 OK
ACK    -> không bao giờ có response
BYE    -> 200 OK
CANCEL -> 200 OK (CANCEL) + 487 (INVITE transaction)
OPTIONS -> 200 OK, body chứa stats
```

---

## 5. Bản đồ khái niệm

Cột "Test" là unit test thật trong `pocketledger_tests`; cột "Bench" là dòng in
ra từ `pocketledger_bench`. Không có endpoint nào cho lab.

| # | Khái niệm | Module | Unit test | Bench |
|---|---|---|---|---|
| 1 | C++ vs C | `domain/types.hpp` | `new` gọi ctor, `malloc` thì không | — |
| 2 | Pointer vs reference | `store`, `LedgerService` | ref thấy thay đổi; `optional` thay cho null pointer | — |
| 3 | OOP / virtual | `IStore` + 2 adapter | dispatch qua base, `virtual ~` gọi đúng dtor | — |
| 4 | Lambda | `Aggregator` | capture by value copy, by ref thấy thay đổi | — |
| 5 | Memory leak | `LiveCounter` | `alive()==0` sau scope; cycle cần `weak_ptr` | — |
| 6 | thread vs async | `concurrency` | cùng kết quả, exception qua `future.get()` | `thread vs async` |
| 7 | ctor vs dtor | `ScopedTimer`, `Tracker` | thứ tự init theo khai báo, dtor ngược | — |
| 8 | vector vs array | `tests` | `capacity` 1→2→4; `array` không realloc | `vector growth` |
| 9 | map vs unordered_map | `Aggregator` | hai cách ra cùng tổng, thứ tự khác nhau | `map vs unordered_map` |
| 10 | hashmap vs hashtable | `HashTable`, `TransactionIndex` | load factor, collision, rehash, dump bucket | `hash insert/find` |
| 11 | smart vs raw | `LedgerService`, `tests` | `use_count`, cycle leak, `weak_ptr::lock` | `make_unique vs make_shared` |

**Bonus:** RAII, move semantics, `const` correctness, `optional`, `string_view`,
`mutex`/`atomic`, data race, sanitizer.

---

## 6. Ba đoạn code khó (học kỹ)

**Hash table — bucket dump**

```
bucket_count = 8, size = 5, load_factor = 0.625
[2] -> ("tx-1", ...) -> ("tx-7", ...)   // collision
```

Hash table = mảng bucket + `hash(key) % bucket_count`. Collision: chaining
(`std::list` mỗi bucket). Vượt load factor → rehash (gấp đôi bucket, phân bố
lại toàn bộ). `dump()` in đúng dạng trên để nhìn thấy collision bằng mắt.

**shared_ptr cycle**

```cpp
struct Node { std::shared_ptr<Node> next; };
auto a = std::make_shared<Node>();
auto b = std::make_shared<Node>();
a->next = b;  // use_count 2
b->next = a;  // use_count 2, không bao giờ về 0 -> leak
```

Sửa: một chiều dùng `std::weak_ptr`. `weak_ptr::lock()` trả `shared_ptr` nếu
còn sống. Test đếm `LiveCounter::alive()` trước/sau để chứng minh, không tin
bằng mắt.

**TCP framing — dính gói và rách gói**

```cpp
// mỗi connection một buffer; chỉ xử lý khi đủ header + body
auto end = buf.find("\r\n\r\n");
if (end == std::string::npos) return;             // rách header: chờ thêm
auto head = parse_headers(buf.substr(0, end));
auto need = end + 4 + head.contentLength;
if (buf.size() < need) return;                    // rách body: chờ thêm
handle(std::string_view{buf}.substr(0, need));
buf.erase(0, need);                               // dính gói: giữ phần thừa
```

Ba lỗi thường gặp: xử lý ngay khi `async_read_some` trả về (chưa đủ gói), giả
định một `read` = một message, và quên `erase` phần dư khi hai bản tin dính
nhau.

---

## 7. Roadmap 4 buổi

| Buổi | Việc | Xong khi |
|---|---|---|
| 1 | CMake + presets + `domain` + `store` + `LedgerService` + test khung | `no-deps` build + ctest pass |
| 2 | `HashTable` + `Aggregator` + 11 test + `bench` + ASan | bảng bench in ra; ASan sạch |
| 3 | Drogon 4 endpoint + `LedgerPlugin` + 2 advice | 4 route chạy qua curl |
| 4 | Mini-SIP TCP/UDP + 10 script lỗi + GDB/ASan | script pass; không crash/leak |

Nếu chỉ có 2 buổi: buổi 1 + buổi 4 (core + Mini-SIP).

---

## 8. Hạ tầng & công cụ

### 8.1 CMake — target-based, preset

| Target | Loại | Chứa | Phụ thuộc |
|---|---|---|---|
| `pocketledger_options` | INTERFACE | C++17, cờ cảnh báo | — |
| `pocketledger_core` | STATIC | domain, store, service, hash table, aggregator | `Threads` |
| `pocketledger_sip` | STATIC | parse bản tin + state machine (không socket) | core only |
| `pocketledger_http` | STATIC | 4 controller, codec, envelope, plugin, advice | `drogon` + core |
| `pocketledger_app` | EXECUTABLE | `main.cpp` + `config.json` | http |
| `pocketledger_asio` | EXECUTABLE | Mini-SIP TCP + UDP | `Boost::asio` + sip |
| `pocketledger_tests` | EXECUTABLE | 11 concept test (CTest) | core only |
| `pocketledger_sip_tests` | EXECUTABLE | framing + state machine test (CTest) | sip only |
| `pocketledger_bench` | EXECUTABLE | bảng số đo terminal | core only |
| `pocketledger_gdb_demo` | EXECUTABLE | crash cố ý cho GDB | core only |

`pocketledger_tests`, `pocketledger_sip_tests` và `pocketledger_bench` chỉ link
thư viện không phụ thuộc ngoài, nên chạy được ở preset `no-deps`. Nếu ai lỡ
include `drogon/` hay `boost/` vào core/sip, build `no-deps` gãy ngay:
**hàng rào kiến trúc do compiler giữ.**

Checklist:

- [ ] Chỉ `target_*`; không `include_directories`/`link_libraries` toàn cục.
- [ ] `target_compile_features(... cxx_std_17)`.
- [ ] `pocketledger_core` không include `drogon/`, `boost/`, `json/json.h`.
- [ ] `find_package(Drogon QUIET)`, `find_package(Boost QUIET)`; thiếu thì in
      `STATUS` và bỏ target, không `FATAL_ERROR`.
- [ ] Option `BUILD_HTTP`, `BUILD_NET`, `BUILD_TESTS`, `BUILD_BENCH`,
      `ENABLE_ASAN`, `ENABLE_TSAN`.
- [ ] Preset `debug`, `release`, `asan`, `tsan`, `no-deps`.
- [ ] CTest + `install(TARGETS ...)` + `compile_commands.json`.
- [ ] Build out-of-source: `build/<preset>`.

```
cmake --preset no-deps && cmake --build --preset no-deps && ctest --preset no-deps
cmake --preset asan   && cmake --build --preset asan
```

**Đạt khi:** máy không có Boost/Drogon vẫn build/test; `asan` sạch; giải thích
được `INTERFACE` vs `STATIC`, `PUBLIC/PRIVATE/INTERFACE`, preset để làm gì.

### 8.2 GDB — bug cố ý + biên bản thật

Target `pocketledger_gdb_demo`: `--div` (SIGFPE), `--null` (SIGSEGV), `--throw`,
`--oob`, `--clean` cho CTest. Kèm `DEBUGGING.md` chép output thật.

Sáu bài: `break/run/bt/frame/info locals/print`; conditional breakpoint;
`watch`; `catch throw`; core dump; `gdb -tui`.

### 8.3 Mini-SIP — acceptance

```
pocketledger_asio --tcp-port 5070 --udp-port 5071 \
  --timeout 30 --linger 32 --conn-idle 30 --ring-delay 200 --threads 2
```

Phải chứng minh được, mỗi mục một script:

| Script | Gửi gì | Kỳ vọng |
|---|---|---|
| `scripts/sip_udp_ok.sh` | INVITE → ACK → BYE qua UDP | `100`, `180`, `200` rồi `200` cho BYE |
| `scripts/sip_tcp_split.sh` | INVITE bị chẻ làm 3 lần ghi, có sleep | vẫn `180`/`200` (rách gói) |
| `scripts/sip_tcp_sticky.sh` | 2 INVITE dính trong 1 lần ghi | 2 dialog riêng (dính gói) |
| `scripts/sip_reinvite.sh` | INVITE → ACK → re-INVITE | `200 OK`, state vẫn Established, `lastSeen` mới |
| `scripts/sip_2xx_retransmit.sh` | INVITE rồi **không** ACK | thấy 200 lặp lại `T1, 2·T1, 4·T1…`; gửi ACK thì dừng |
| `scripts/sip_cancel_487.sh` | INVITE rồi CANCEL | `200` cho CANCEL + `487` cho INVITE; ACK cái 487 |
| `scripts/sip_malformed.sh` | thiếu `Call-ID`, CL âm, CL > 64 KiB, rác | toàn `400`, server sống |
| `scripts/sip_slowloris.sh` | nhỏ giọt header, không gửi `\r\n\r\n` | cắt ở 8 KiB / `--conn-idle`, RAM không phình |
| `scripts/sip_drop.sh` | INVITE rồi bỏ BYE | session còn tới `--timeout`, sau đó `swept` |
| `scripts/sip_burst.sh` | 100 cuộc gọi song song (python) | không crash, stats khớp |

**Đạt khi:** 10 script exit 0; chạy lại dưới ASan không leak; `gdb -p` thấy
`TERMINATED` được giữ đúng `--linger` rồi mới xoá; retransmit 200 OK dừng ngay
khi ACK; giải thích được `io_context`, buffer lifetime, `strand` vs `mutex`,
write queue, TCP vs UDP.

### 8.4 Đồ rẻ

| Món | Artifact | Claim |
|---|---|---|
| Docker | `Dockerfile` multi-stage | Docker, multi-stage |
| CI | `.github/workflows/ci.yml` build + CTest + ASan | GitHub Actions |

Không làm Terraform, Ansible, k6, Postman, microservices.

---

## 9. Build & chạy

**Chỉ core (không cần gì ngoài compiler)**

```bash
cmake --preset no-deps && cmake --build --preset no-deps && ctest --preset no-deps
./build/no-deps/pocketledger_bench
```

**Windows (MSVC + vcpkg, cho Drogon)**

```powershell
git clone https://github.com/microsoft/vcpkg D:\vcpkg
D:\vcpkg\bootstrap-vcpkg.bat
D:\vcpkg\vcpkg install drogon boost-asio --triplet x64-windows

cmake -B build -S . `
  -DCMAKE_TOOLCHAIN_FILE=D:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
build\Release\PocketLedger.exe    # http://localhost:8848
```

**Windows (MinGW, cho Mini-SIP với Boost headers)**

```powershell
cmake -B build/net -S . -G Ninja `
  -DBUILD_HTTP=OFF -DBUILD_NET=ON `
  -DBOOST_ROOT=D:/boost_1_86_0
cmake --build build/net
./build/net/pocketledger_asio.exe --tcp-port 5070 --udp-port 5071
```

**Linux / WSL (asan, tsan)**

```bash
sudo apt install libjsoncpp-dev uuid-dev zlib1g-dev libssl-dev libboost-dev
cmake --preset asan && cmake --build --preset asan && ctest --preset asan
```

---

## 10. Demo & tự kiểm tra

Script 2 phút:

1. `ctest` → 11 concept + SIP test pass, in tên từng test.
2. `pocketledger_bench` → bảng vector/map/hash/thread trên máy đang chạy.
3. `scripts/sip_udp_ok.sh` → 100 → 180 → 200 → ACK → BYE, đúng thứ tự.
4. `scripts/sip_2xx_retransmit.sh` → 200 lặp lại tới khi ACK;
   `sip_cancel_487.sh` → 200 cho CANCEL + 487 cho INVITE.
5. `scripts/sip_slowloris.sh` → bị cắt ở 8 KiB / `--conn-idle`, RAM phẳng;
   `sip_tcp_split.sh` → bản tin rách vẫn đúng.
6. Chạy lại dưới ASan/TSan, không crash/leak.

Checklist (trả lời ≤ 60 giây, có ví dụ từ project):

- [ ] Vẽ call flow `INVITE → 100 → 180 → 200 → ACK`; vì sao ACK không có
      response và không bao giờ được trả 481.
- [ ] Transaction ≠ dialog; CANCEL trả `200` cho CANCEL + `487` cho INVITE.
- [ ] Vì sao 2xx retransmit ở TU (Timer G/H), vì sao giữ `TERMINATED`
      `--linger` ≈ `64·T1` (Timer J).
- [ ] Dialog key = `Call-ID` + from-tag + to-tag; cùng Call-ID khác tag =
      forking.
- [ ] `unique_ptr` / `shared_ptr` / `weak_ptr` + chi phí, cycle leak.
- [ ] `map` O(log N) vs `unordered_map` O(1) trung bình.
- [ ] Viết lại `HashTable::insert` + rehash từ trí nhớ.
- [ ] `std::async` deferred policy; thread khác async ở đâu.
- [ ] Thứ tự init member + bẫy init-list.
- [ ] Base dtor `virtual`, slicing.
- [ ] `vector` vs `array` (realloc, cache locality).
- [ ] Lambda capture by value vs by ref.
- [ ] TCP framing: dính gói, rách gói, vì sao cần `Content-Length`.
- [ ] Slowloris: cap header 8 KiB + `--conn-idle` + cap body.
- [ ] `strand` vs `mutex`, write queue, và vì sao `string_view` không được
      sống qua `buffer.erase`.
- [ ] Controller Drogon là singleton → state request ở đâu.

---

## 11. Claim đúng & cấu trúc

**Nói** (khi đã làm):

- "Ledger core C++17 có 11 module khái niệm, mỗi module một unit test; concept
  nào đo được thì in một dòng benchmark ra terminal."
- "Mini-SIP diagnostic server trên Boost.Asio, call flow đúng RFC 3261:
  `INVITE → 100 → 180 → 200 → ACK`, ACK không bao giờ có response, CANCEL trả
  `200` + `487`, re-INVITE hợp lệ; retransmit 2xx tới khi ACK; dialog key là
  `Call-ID` + hai tag."
- "Framing `Content-Length` cho TCP (dính/rách gói) với trần header 8 KiB, body
  64 KiB và idle timeout per connection (slowloris); `strand` + write queue cho
  socket."
- "Kiểm chứng chịu lỗi bằng 10 script (malformed, rách, sticky, slowloris,
  retransmit, CANCEL 487, drop, burst), chạy dưới ASan/UBSan, debug bằng GDB."
- "Drogon: 4 endpoint CRUD, plugin làm composition root, advice cho request id
  và timing."

**Không nói** (khi chưa làm): microservices, message queue, Redis/Postgres,
Terraform/Ansible, "high-throughput", "giảm X% latency".

**Cấu trúc**

```
PocketLedger/
├── AGENTS.md
├── README.md
├── CMakeLists.txt
├── CMakePresets.json
├── config.json
├── Dockerfile
├── include/pocketledger/
│   ├── domain/{types.hpp,error.hpp}
│   ├── core/{hash_table.hpp,transaction_index.hpp,aggregator.hpp,
│   │          instrumentation.hpp}
│   ├── store/store.hpp
│   ├── app/ledger_service.hpp
│   ├── sip/{message.hpp,session.hpp}
│   ├── http/{codec.hpp,envelope.hpp,plugin.hpp}
│   └── concurrency/concurrency.hpp
├── src/
│   ├── main.cpp
│   ├── app/ledger_service.cpp
│   ├── core/{aggregator.cpp,instrumentation.cpp}
│   ├── store/store.cpp
│   ├── sip/{message.cpp,session.cpp}
│   ├── net/{sip_main.cpp,sip_server.cpp,sip_server.hpp}
│   ├── http/{codec.cpp,envelope.cpp,plugin.cpp,controllers/*.cpp}
│   └── bench/main.cpp
├── debug/gdb_demo.cpp
├── scripts/{sip_udp_ok.sh,sip_tcp_split.sh,sip_tcp_sticky.sh,
│            sip_reinvite.sh,sip_2xx_retransmit.sh,sip_cancel_487.sh,
│            sip_malformed.sh,sip_slowloris.sh,sip_drop.sh,sip_burst.sh}
├── tests/{check.hpp,test_core.cpp,test_sip.cpp}
├── .github/workflows/ci.yml
├── DEBUGGING.md
└── ASIO_NOTES.md
```
