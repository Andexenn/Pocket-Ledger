# PocketLedger

**Thư viện lõi quản lý sổ chi tiêu viết bằng C++17, kết hợp 11 bài thực hành khái niệm và một máy chủ chẩn đoán Mini-SIP.**
Dự án không làm frontend và không tách 11 endpoint HTTP riêng cho từng bài học. Mỗi khái niệm C++ đều được kiểm chứng bằng unit test và in số đo hiệu năng thực tế ra terminal. Drogon chỉ giữ đúng 4 endpoint CRUD để thực hành plugin và advice; Boost.Asio là phần tập trung rèn luyện về tách gói (framing), call flow chuẩn RFC 3261, máy trạng thái (state machine) và xử lý timeout.

- **Gọn nhẹ thực sự:** gồm 2 thư viện tĩnh lõi (`core`, `sip`), 1 adapter lưu trữ tùy chọn (`sqlite`), 3 bộ test, 1 chương trình benchmark và 2 server tùy chọn.
- **Trung thực về số liệu:** kết quả đo được in trực tiếp từ máy đang chạy, không tự bịa thông số latency hay throughput.
- **Cổng kiểm soát chất lượng:** preset `no-deps` đảm bảo luôn biên dịch và chạy test phần lõi thành công trên máy không cài Drogon, Boost hay SQLite3.

---

## 1. Phạm vi

**Các phần thực hiện**

- Phần lõi Ledger: quản lý tài khoản (`account`), giao dịch (`transaction`), tổng hợp (`summary`) theo danh mục/tháng và chuyển khoản (`transfer`).
- Lưu trữ bền vững với **SQLite3 (`pocketledger_sqlite`)**: triển khai `IAccountStore` và `ITransactionStore` trực tiếp trên SQLite3 C API (`sqlite3.h`), tự khởi tạo schema, dùng prepared statement, giao dịch SQL (`BEGIN`/`COMMIT`/`ROLLBACK`) và bọc tài nguyên C bằng RAII; gắn vào `LedgerPlugin` qua `db_path` trong `config.json`.
- 11 module khái niệm C++, mỗi module đi kèm **một unit test**; với các khái niệm đo đạc được hiệu năng thì bổ sung thêm **một dòng benchmark**.
- Drogon: 4 endpoint CRUD cơ bản kết hợp `LedgerPlugin` và 2 advice (`RequestId`, `Timing`), đọc/ghi dữ liệu thật xuống SQLite3.
- `pocketledger_asio`: máy chủ Mini-SIP hỗ trợ cả TCP và UDP — bám sát call flow chuẩn RFC 3261 (`INVITE → 100 → 180 → 200 → ACK`), tách gói theo `Content-Length`, định danh dialog bằng `Call-ID` cùng 2 tag, tự gửi lại (retransmit) phản hồi `2xx` cho đến khi nhận `ACK`, trả `487` khi gặp `CANCEL`, bộ dọn session hết hạn (timeout sweeper) và ghi log truy vết theo từng dialog.
- Bộ script Bash kiểm thử các tình huống: call flow chuẩn, bản tin sai định dạng (malformed), gói tin bị tách/dính (split/sticky packet), tấn công slowloris, retransmit `2xx`, `CANCEL 487`, rớt gói (dropped packet) và tải đột biến (burst).
- Target thực hành gỡ lỗi bằng GDB; tích hợp ASan/UBSan và TSan cho phần xử lý đồng thời (concurrency).

**Các phần không làm**

- Frontend, Chart.js, CORS filter và 11 endpoint riêng lẻ cho từng bài lab.
- Cơ sở dữ liệu client-server (Postgres, MySQL), ORM, xác thực (auth), Redis, message queue hay kiến trúc microservices.
- Tự bịa đặt số liệu latency hay throughput.

---

## 2. Mô hình dữ liệu (Domain)

```
Account (ví)                 Transaction (giao dịch)
-----------                  ------------------------
id, name, balance            id, accountId, category,
                             amount, timestamp, note
```

`Money` được biểu diễn bằng `std::int64_t` tính theo đơn vị cent, tuyệt đối không dùng `double` cho tiền tệ. Kiểu này hỗ trợ sẵn các toán tử cộng và so sánh, đồng thời không cho phép cộng trực tiếp với kiểu `int` thông thường — một kiểu dữ liệu mạnh (strong type) gần như không tốn chi phí runtime nhưng chặn đứng được cả một nhóm lỗi ngay từ lúc biên dịch.

Khi lưu xuống SQLite3, hai thực thể này ánh xạ trực tiếp sang hai bảng (tiền tệ vẫn lưu dưới dạng `INTEGER` theo đơn vị cent):

```sql
CREATE TABLE IF NOT EXISTS accounts (
    id      TEXT PRIMARY KEY,
    name    TEXT NOT NULL,
    balance INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS transactions (
    id         TEXT PRIMARY KEY,
    account_id TEXT NOT NULL REFERENCES accounts(id),
    category   TEXT NOT NULL,
    amount     INTEGER NOT NULL,
    timestamp  INTEGER NOT NULL,
    note       TEXT NOT NULL DEFAULT ''
);
```

Domain thứ hai là mô hình SIP thu nhỏ, trong đó phần phân tích bản tin (parse) và máy trạng thái nằm ở `pocketledger_sip`, còn phần xử lý socket nằm ở `pocketledger_asio`:

```
Session
-------
dialog: callId + fromTag + toTag
state: Init -> Ringing -> Accepted -> Established -> Terminated
acked, lastSeen, retransmit timer
```

---

## 3. Kiến trúc

Mục tiêu thiết kế là **mỗi khái niệm C++ nằm trọn trong một module có chiều sâu và kiểm chứng được qua unit test**, còn tầng HTTP và SIP chỉ đóng vai trò lớp chuyển đổi (adapter) mỏng ở bên ngoài.

```
        ┌──────────────────────┐        ┌───────────────────────────────────┐
        │ pocketledger_http    │        │ pocketledger_asio                 │
        │ Drogon, 4 endpoint   │        │ Mini-SIP TCP + UDP                │
        │ plugin + 2 advice    │        │ socket + timer + signal           │
        └──────────┬───────────┘        └─────────────────┬─────────────────┘
                   │ kiểu C++ thuần                       │ sip::parse, SessionManager
        ┌──────────▼──────────────────────────────────────▼─────────────────┐
        │ pocketledger_core — chỉ dùng STL, không Drogon / Boost / SQLite3  │
        │   LedgerService    use case + khóa (thread-safe)                  │
        │   domain           Account, Transaction, Money, Error             │
        │   store            IAccountStore / ITransactionStore              │
        │   core             HashTable, TransactionIndex, Aggregator,       │
        │                    ScopedTimer, LiveCounter, Tracker              │
        └──────────▲────────────────────────▲───────────────────────▲───────┘
                   │ cài đặt IStore         │                       │
        ┌──────────┴───────────┐  ┌─────────┴──────────┐  ┌─────────┴───────────┐
        │ pocketledger_sqlite  │  │ pocketledger_tests │  │ pocketledger_bench  │
        │ SQLite3 C API (.db)  │  │ 11 concept tests   │  │ bảng số đo terminal │
        └──────────────────────┘  └────────────────────┘  └─────────────────────┘
```

- `pocketledger_sip` (phần parse bản tin và state machine) là thư viện tĩnh riêng nằm giữa `pocketledger_asio` và `pocketledger_core`. Vì không phụ thuộc vào socket, toàn bộ các bài test framing và timeout đều chạy được ngay ở preset `no-deps`.
- `pocketledger_sqlite` là thư viện tĩnh tùy chọn triển khai `IAccountStore` và `ITransactionStore` bằng SQLite3 C API. Vì `pocketledger_core` chỉ biết đến hai interface thuần C++ này, tầng lõi không bao giờ `#include <sqlite3.h>` và cổng `no-deps` vẫn hoàn toàn nguyên vẹn.

**Ba nguyên tắc kiến trúc**

1. **Không để kiểu dữ liệu HTTP/SIP/DB lọt vào tầng lõi.** Các kiểu như `HttpRequestPtr`, `Json::Value`, `asio::ip::tcp::socket` hay `sqlite3*` / `sqlite3_stmt*` chỉ được phép xuất hiện trong tầng adapter tương ứng. Nhờ `pocketledger_core` không hề `#include` Drogon, Boost hay SQLite3, preset `no-deps` luôn có thể build và chạy test phần lõi một cách độc lập. Do đó, chính cổng `no-deps` đóng vai trò kiểm chứng ranh giới kiến trúc.
2. **Giữ adapter thật mỏng.** HTTP handler chỉ thực hiện đúng một luồng: đọc request → gọi `codec::parse_*` → gọi `LedgerService` → trả kết quả qua `envelope::respond`. SIP handler chỉ làm: đọc luồng byte → gọi `sip::parse` → chuyển cho `SessionManager` → gửi response. Tương tự, SQLite adapter chỉ chuyển đổi giữa bản ghi SQL và kiểu domain C++.
3. **Chỉ dùng `virtual` ở những điểm nối thực sự có nhiều bản cài đặt.** `LedgerService` là một class cụ thể và được test trực tiếp với store thật. Chỉ có tầng store mới tách thành interface, vì ở đây thực sự tồn tại ba triển khai: `MemoryStore` (test không phụ thuộc ngoài), `InstrumentedStore` (decorator đếm số lần gọi cho bài lab) và `SqliteStore` (lưu trữ bền vững trên SQLite3).

### 3.1 Phần lõi (Core) — Interface các module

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
    mutable std::shared_mutex mu_;            // đọc dùng shared_lock, ghi dùng unique_lock
    std::unique_ptr<IAccountStore> accounts_;
    std::unique_ptr<ITransactionStore> transactions_;
};
```

```cpp
// store/store.hpp — interface hẹp, không dùng template CRUD chung
class ITransactionStore {
  public:
    virtual ~ITransactionStore() = default;   // destructor của lớp cơ sở bắt buộc phải virtual
    virtual void insert(const Transaction&) = 0;
    virtual bool erase(const TransactionId&) = 0;
    virtual std::optional<Transaction> find(const TransactionId&) const = 0;
    virtual std::vector<Transaction> all() const = 0;
};
```

| Module | Interface gọn nhẹ | Ẩn bên trong | Kiểm chứng |
|---|---|---|---|
| `LedgerService` | 8 use case, `Result<T>`/`Status` | cơ chế khóa, thứ tự kiểm tra số dư | `test_core` |
| `Aggregator` | `aggregate(range) -> Summary`, `sumIf(range, pred)` | `map` vs `unordered_map`, `array<Money,12>` | test + bench |
| `HashTable<K,V>` | `insert / find / erase / loadFactor / dump` | hàm băm, chaining, rehash | test + `/bench` |
| `TransactionIndex` | `add / get / remove / contains / buckets` | `HashTable` tự cài đặt | test + bench |
| `IStore` + `MemoryStore` | 4 hàm cơ bản | `unordered_map`, `unique_ptr` | test |
| `ScopedTimer` | ctor/dtor, `elapsedUs()` | `steady_clock` | test + bench |
| `LiveCounter` | `alive()`, `created()`, `destroyed()` | `atomic` | test |
| `Tracker` | `events()`, `clear()` | ghi nhận thứ tự gọi ctor/copy/dtor | test |

**Vì sao bỏ `IRepository<T>`?** Một interface CRUD tổng quát (`findAll`/`findById`/`insert`/`update`/`remove`) thường rộng nhưng nông, vì từng hàm chủ yếu chỉ chuyển tiếp lời gọi xuống container bên dưới. Dự án chỉ có đúng hai thực thể nên việc tổng quát hóa bằng template không mang lại thêm giá trị mà chỉ làm phình to điểm nối. Hơn nữa, bộ CRUD chung không thể diễn tả các truy vấn thực tế (như lọc theo danh mục hay theo tháng), buộc tầng service phải tự lọc tay — khiến logic nghiệp vụ bị rò rỉ ra ngoài.

### 3.2 Drogon — Đúng 4 endpoint, đủ trọng tâm để bảo vệ đồ án

Giữ lại những phần thực sự đáng học và lược bỏ các chi tiết mang tính trang trí:

| Giữ lại | Lý do |
|---|---|
| `LedgerPlugin` | Đóng vai trò composition root: đọc `db_path` từ `config.json` để khởi tạo kết nối SQLite3 (hoặc lùi về `MemoryStore` khi không bật SQLite3) rồi tiêm vào `LedgerService`; vì controller, filter và plugin trong Drogon đều là singleton nên không thể truyền phụ thuộc qua constructor |
| `registerPreRoutingAdvice` | Sinh mã `requestId` cho mỗi request mà không làm gián đoạn luồng xử lý |
| `registerPostHandlingAdvice` | Đo thời gian xử lý `elapsedUs`, bởi chỉ tại bước này đối tượng response mới sẵn sàng |
| 4 endpoint CRUD | Đủ để trình bày đầy đủ về `HttpController`, `METHOD_ADD` và quyền sở hữu (ownership) của callback |

Những phần được lược bỏ: static SPA, Chart.js, CORS preflight, 11 controller cho các bài lab và advice gắn `X-Request-Id` vào response (không cần thiết khi không có frontend).

Vì controller là singleton dùng chung trên mọi IO thread, tuyệt đối **không** lưu trạng thái của từng request trong biến thành viên; dữ liệu theo từng request phải đặt vào `req->attributes()`, còn service được lấy thông qua `app().getPlugin<LedgerPlugin>()`. Ngoài ra, handler chạy trực tiếp trên IO thread nên cần xử lý thật nhẹ; các tác vụ nặng phải đẩy sang một thread riêng rồi mới gọi `callback` từ luồng đó.

### 3.3 Mini-SIP — Phần tạo điểm nhấn

Đây là một máy chủ chạy đồng thời TCP và UDP. Tuy không phải một SIP stack đầy đủ, nhưng **call flow và ngữ nghĩa transaction phải tuân thủ chuẩn RFC 3261** — bởi các buổi phỏng vấn về IMS gần như luôn mở đầu bằng yêu cầu "vẽ call flow".

**Định dạng bản tin** (dạng văn bản, header theo kiểu SIP, kết thúc phần header bằng cặp ký tự `CRLF CRLF`):

```
INVITE sip:bob@127.0.0.1 SIP/2.0
Via: SIP/2.0/UDP 127.0.0.1:5070;branch=z9hG4bK-1
From: <sip:alice@127.0.0.1>;tag=a1
To: <sip:bob@127.0.0.1>
Call-ID: call-42
CSeq: 1 INVITE
Content-Length: 0

```

Các trường bắt buộc gồm: `Call-ID`, `CSeq`, `From`, `To`, `Content-Length`. Nếu bản tin thiếu trường hoặc sai cú pháp, server trả về `400 Bad Request`, không bị crash và không lưu lại bất kỳ trạng thái nào.

**Call flow (đúng thứ tự, không được bỏ bước)**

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

- `200 OK` là **phản hồi cuối (final response) cho `INVITE`**, do UAS tự động sinh ra sau khoảng trễ `--ring-delay` ms (mô phỏng thời gian đầu bên kia nhấc máy). Nếu không có `200 OK`, gói `ACK` sẽ chẳng có gì để xác nhận — đây là lỗi dễ bị bắt bẻ nhất khi vẽ call flow.
- **`ACK` không bao giờ có response**, kể cả khi đến sai trạng thái: server chỉ im lặng bỏ qua. Trả `481` cho `ACK` là tự làm sai nguyên tắc giao thức.
- **`CANCEL` khi đang ở trạng thái `RINGING`**: server trả `200 OK` cho chính yêu cầu **`CANCEL`**, đồng thời gửi `487 Request Terminated` cho **`INVITE` transaction**; sau đó UAC phải gửi `ACK` xác nhận gói `487`. Chi tiết này chứng minh rõ ràng việc hiểu **transaction khác với dialog**.
- **`CANCEL` sau khi đã gửi `200 OK`**: trả về `481` vì cuộc gọi đã được chấp nhận, không còn gì để hủy.
- **`re-INVITE`** (gói `INVITE` thứ hai trên dialog đang hoạt động, theo RFC 3261 §14) là hoàn toàn hợp lệ: server trả `200 OK`, giữ nguyên trạng thái hiện tại và cập nhật `lastSeen`. Trả `481` ở đây là đi ngược lại đặc tả giao thức. Tiện đây cũng có thể bàn thêm về cơ chế session timer trong RFC 4028.
- **`BYE` trên early dialog**: phía gọi (caller) được phép gửi (RFC 3261 §15), còn phía nhận (callee) thì không. Do server chỉ nhận `BYE` từ phía caller nên trường hợp này là hợp lệ.
- Mọi response đều giữ nguyên (echo) các trường `Via`, `From`, `Call-ID`, `CSeq`; riêng trường `To` được echo lại và **gắn thêm `tag`** cho phản hồi `180` và `200`. Trường `Content-Length` luôn phải có mặt.

**Khóa định danh dialog thực sự:** `Call-ID + from-tag + to-tag`, chứ không phải chỉ riêng `Call-ID`. `SessionManager` quản lý phiên bằng khóa `DialogId{callId, fromTag, toTag}`; trước khi có `to-tag`, hệ thống tra cứu tạm theo `(callId, fromTag)` rồi UAS sẽ sinh tag mới. Hệ quả rất đáng lưu ý: hai bản tin có cùng `Call-ID` nhưng khác `from-tag` sẽ hình thành **hai dialog riêng biệt** (hiện tượng forking), không phải một.

**Gửi lại `2xx` (Retransmission & Timer G/H)**

Phản hồi `200 OK` không được tầng transaction bảo vệ truyền lại: chính tầng TU phải tự gửi lại cho đến khi nhận được `ACK`, theo chu kỳ `T1, 2·T1, 4·T1…` (với `T1 = 500 ms`), và dừng lại khi `ACK` tới hoặc khi hết hạn `64·T1`. Mỗi session ở trạng thái `ACCEPTED` sẽ giữ sẵn mảng byte của gói `200 OK` cùng một `steady_timer`, và hủy timer ngay khi nhận `ACK`. Đây là lý do bắt buộc phải tách riêng trạng thái `ACCEPTED` thay vì chuyển thẳng từ `RINGING` sang `ESTABLISHED`. (Lưu ý để ghi điểm khi giải thích: Timer G/H vốn thuộc tầng transaction dành cho các final response **không phải `2xx`**; riêng `2xx` là trường hợp ngoại lệ do TU trực tiếp đảm nhận việc gửi lại.)

**Máy trạng thái (State machine)**

| Nhận | Trạng thái hiện tại | Chuyển sang | Phản hồi |
|---|---|---|---|
| `INVITE` | chưa có, hoặc đã `Terminated` | Init → Ringing → Accepted | `100 Trying`, `180 Ringing`, `200 OK` |
| `INVITE` (re-INVITE) | Accepted / Established | giữ nguyên, cập nhật `lastSeen` | `200 OK` |
| `ACK` | Accepted | → Established | **không bao giờ phản hồi** |
| `ACK` | mọi trạng thái khác (kể cả lạc gói) | giữ nguyên | **không bao giờ phản hồi** |
| `BYE` | Ringing (caller) / Accepted / Established | → Terminated | `200 OK` |
| `CANCEL` | Ringing | → Terminated | `200 OK` + `487` cho INVITE |
| `CANCEL` | Accepted / Established | giữ nguyên | `481` (đã có final response) |
| `OPTIONS` | bất kỳ | giữ nguyên, cập nhật `lastSeen` | `200 OK` + `sessions= active= handled= rejected=` |
| lệnh sai trạng thái (trừ `ACK`) | bất kỳ | giữ nguyên | `481 Call/Transaction Does Not Exist` |

**Tách gói tin (Framing)**

- **UDP:** mỗi datagram tương ứng đúng một bản tin. Datagram rỗng hoặc thiếu header bắt buộc sẽ bị trả về `400`.
- **TCP:** dữ liệu truyền theo dòng byte liên tục nên dễ xảy ra hiện tượng **dính gói** (nhiều bản tin đến trong một lần đọc) hoặc **rách gói** (một bản tin bị chia nhỏ qua nhiều lần đọc). Mỗi kết nối duy trì một buffer riêng: đọc phần header cho đến khi gặp `\r\n\r\n`, lấy giá trị `Content-Length: N`, sau đó chờ nhận đủ `N` byte phần thân (body) mới đem đi xử lý. Các byte dư phía sau được giữ lại trong buffer cho bản tin kế tiếp.
- **Giới hạn an toàn:** áp trần cứng 8 KiB cho header, 64 KiB cho body và đặt **idle timeout cho từng kết nối** (`--conn-idle`, mặc định 30 giây). Nếu thiếu hai chốt chặn này, server sẽ dễ bị tấn công slowloris: client chỉ cần gửi nhỏ giọt từng byte mà không bao giờ gửi `\r\n\r\n`, khiến buffer phình to đến khi cạn bộ nhớ. Đây là rủi ro DoS thực tế chứ không chỉ nằm trên lý thuyết.
- **Vòng đời bộ nhớ (Lifetime):** bộ parser trả về `std::string_view` trỏ thẳng vào buffer; chỉ được sử dụng view này trong lúc xử lý rồi mới gọi `erase`. Tuyệt đối không giữ lại `string_view` sau khi đã `erase`.
- Nếu `Content-Length` âm, không phải số hợp lệ hoặc lớn hơn 64 KiB → trả về `400` và đóng kết nối (với TCP).

**Lưu trữ session, xử lý đồng thời và bộ dọn dẹp (Sweeper)**

- Dùng `std::unordered_map<DialogId, Session>` kết hợp `std::shared_mutex` (đọc dùng `shared_lock`, ghi dùng `unique_lock`).
- Tham số `--threads N` khởi chạy `N` luồng chạy vòng lặp `io_context`. Mỗi kết nối được gắn vào một `asio::strand` riêng: các thao tác đọc, ghi và timer đều đi qua strand này nên không bao giờ có hai handler chạm vào cùng một socket tại cùng một thời điểm. Mỗi kết nối cũng có hàng đợi ghi riêng (tại một thời điểm chỉ có đúng một `async_write` đang chạy), vì sweeper hoặc luồng khác cũng có thể phát sinh nhu cầu ghi dữ liệu.
- Sweeper chạy mỗi giây ngay trên `io_context` (không tạo thêm thread riêng): các session ở trạng thái `TERMINATED` được **giữ lại thêm một khoảng `--linger`** (mặc định 32 giây = `64·T1`) để hấp thụ các gói tin gửi lại muộn rồi mới xóa hẳn; các session đang hoạt động nhưng im lặng quá `--timeout` cũng sẽ bị dọn sạch. Việc giữ lại session `TERMINATED` không phải do cơ chế dọn dẹp chậm chạp, mà là hành vi quản lý trạng thái transaction có chủ đích. (Cần phân biệt thêm để ghi điểm: Timer J theo chuẩn áp dụng cho non-INVITE server transaction, trong khi INVITE server transaction dùng Timer I = `T4`. Mốc 32 giây ở đây là giá trị thực dụng theo `64·T1`.)

**Log truy vết (Trace):** mỗi lần chuyển trạng thái được in ra đúng một dòng, đủ thông tin để lọc bằng `grep` theo từng cuộc gọi:

```
[call-42|a1|srv-7] INVITE  -> RINGING      from=<sip:alice@...> to=<sip:bob@...>
[call-42|a1|srv-7] 200 OK  -> ACCEPTED     retransmit T1=500ms
[call-42|a1|srv-7] ACK     -> ESTABLISHED
[call-42|a1|srv-7] CANCEL  -> 200 + 487 (INVITE transaction)
[call-42|a1|srv-7] BYE     -> TERMINATED   durationMs=1532
[call-42|a1|srv-7] lingered 32s (Timer J) then swept
```

**Mở rộng (Stretch): `REGISTER`** — hỗ trợ `REGISTER → 200 OK` kèm lưu contact binding và thời hạn `expires` trong bộ nhớ. Trong thực tế, hoạt động của CSCF luôn bắt đầu từ bước đăng ký (S-CSCF/HSS); có thêm `REGISTER` sẽ giúp demo được trọn vẹn cả luồng đăng ký lẫn luồng thiết lập cuộc gọi.

**Vì sao định vị là "công cụ chẩn đoán" thay vì một chat server?** Vì công cụ này giải đáp trực diện những câu hỏi thường gặp trong JD vị trí CSCF — vẽ call flow, `ACK` có response không, `CANCEL` khác `BYE` ở đâu, tại sao `2xx` phải retransmit, khóa định danh dialog gồm những gì, bản tin bị rách thì xử lý thế nào, session mồ côi ra sao — và mỗi câu trả lời đều có sẵn script cùng log thực tế để chứng minh.

### 3.4 SQLite3 — Kết nối cơ sở dữ liệu thật

`pocketledger_sqlite` cài đặt `IAccountStore` và `ITransactionStore` trực tiếp trên SQLite3 C API (`sqlite3.h`), giúp dữ liệu sổ chi tiêu được lưu xuống file `.db` thật mà không kéo thêm bất kỳ ORM nặng nề nào.

```cpp
// sqlite/sqlite_db.hpp — bọc tài nguyên C bằng RAII (std::unique_ptr + custom deleter)
struct SqliteCloser { void operator()(sqlite3* db) const noexcept { sqlite3_close(db); } };
struct StmtFinalizer { void operator()(sqlite3_stmt* s) const noexcept { sqlite3_finalize(s); } };

using DbPtr   = std::unique_ptr<sqlite3, SqliteCloser>;
using StmtPtr = std::unique_ptr<sqlite3_stmt, StmtFinalizer>;

class SqliteDatabase {
  public:
    static Result<std::shared_ptr<SqliteDatabase>> open(const std::string& path);
    // Mở file bằng sqlite3_open_v2, bật PRAGMA foreign_keys = ON và journal_mode = WAL,
    // sau đó chạy CREATE TABLE IF NOT EXISTS cho accounts và transactions.
    sqlite3* raw() const noexcept;
  private:
    DbPtr db_;
};
```

- **Kết nối và khởi tạo tự động:** `SqliteDatabase::open(path)` mở file DB (mặc định `pocketledger.db` khi chạy server, hoặc `:memory:` khi chạy unit test), bật `PRAGMA foreign_keys = ON` và `PRAGMA journal_mode = WAL`, đồng thời tự động tạo bảng `accounts` và `transactions` nếu chưa có. Khi khởi động `pocketledger_app`, `LedgerPlugin` đọc khóa `"db_path"` trong `config.json` và in rõ đường dẫn DB đang kết nối ra log.
- **RAII cho tài nguyên C:** `sqlite3*` và `sqlite3_stmt*` được quản lý hoàn toàn bằng `std::unique_ptr` kèm custom deleter (`sqlite3_close`, `sqlite3_finalize`), đảm bảo không bao giờ rò rỉ handle ngay cả khi câu lệnh lỗi hoặc thoát sớm.
- **Prepared statement & chống SQL injection:** mọi thao tác `INSERT`, `SELECT`, `UPDATE`, `DELETE` đều dùng tham số `?` qua `sqlite3_prepare_v2` và `sqlite3_bind_*`, tuyệt đối không nối chuỗi SQL từ input người dùng.
- **Giao dịch nguyên tử (Transaction):** các thao tác ghi nhiều bước (như cập nhật số dư khi ghi giao dịch/chuyển khoản) được bọc trong `BEGIN IMMEDIATE ... COMMIT` và tự động `ROLLBACK` nếu có lỗi, đảm bảo số dư và lịch sử giao dịch luôn nhất quán.
- **Kiểm tra trực tiếp trên DB:** sau khi gọi API HTTP hoặc chạy test với file `.db`, có thể mở ngay bằng CLI `sqlite3 pocketledger.db` để truy vấn và kiểm chứng dữ liệu đã được lưu xuống đĩa.

---

## 4. API

**HTTP — Đúng 4 route, không mở rộng thêm**

```
GET    /api/health               { ok, uptimeS }
POST   /api/accounts             { name, balance }   -> 201
GET    /api/accounts/:id                              -> 200 | 404
POST   /api/transactions         { accountId, category, amount, note } -> 201
```

Định dạng phản hồi chung (envelope): `{ "ok": true, "data": {}, "meta": { "elapsedUs": 12, "requestId": "..." } }`.
Mọi lỗi từ tầng domain đều được ánh xạ sang mã HTTP tập trung tại một chỗ duy nhất: `NotFound|UnknownAccount -> 404`, `InvalidAmount|InvalidState|SameAccount -> 400`, `InsufficientFunds -> 409`.

**SIP — Giao thức riêng, không phải HTTP**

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

Cột **Unit test** tương ứng với các bài kiểm thử thực tế trong `pocketledger_tests`; cột **Bench** tương ứng với dòng kết quả được in ra từ `pocketledger_bench`. Không tạo endpoint HTTP nào dành riêng cho các bài lab.

| # | Khái niệm | Module | Unit test | Bench |
|---|---|---|---|---|
| 1 | C++ vs C | `domain/types.hpp` | `Concept01CppVsC.NewRunsConstructorMallocDoesNot` | — |
| 2 | Pointer vs reference | `store`, `LedgerService` | `Concept02PointerVsReference.ReferenceSeesMutationAndOptionalIsNotAPointer` | — |
| 3 | OOP / `virtual` | `IStore` + 3 adapter (`Memory`, `Instrumented`, `Sqlite`) | `Concept03Virtual.DispatchAndBaseDeleteRunTheDerivedDestructor` | — |
| 4 | Lambda | `Aggregator` | `Concept04Lambda.CaptureByValueCopiesAndCaptureByReferenceSeesChange` | — |
| 5 | Rò rỉ bộ nhớ (Memory leak) | `LiveCounter` | `Concept05LiveCounter.TracksLiveCreatedAndDestroyedObjects`, `Concept05LiveCounter.SharedPointerCycleLeaksAndWeakPointerBreaksIt` | — |
| 6 | `thread` vs `async` | `concurrency` | `Concept06ThreadVsAsync.*` | `thread vs async` |
| 7 | Constructor vs destructor | `ScopedTimer`, `Tracker` | `Concept07ScopedTimer.ReportsElapsedTimeForItsScope`, `Concept07Tracker.RecordsConstructionCopyAndDestructionOrder` | — |
| 8 | `vector` vs `array` | `tests` | `Concept08VectorVsArray.VectorGrowsAndArrayDoesNotReallocate` | `vector growth` |
| 9 | `map` vs `unordered_map` | `Aggregator` | `Concept09MapVsUnorderedMap.SameTotalsWithContainerSpecificOrdering` | `map vs unordered_map` |
| 10 | HashMap vs HashTable | `HashTable`, `TransactionIndex` | `Concept10HashTable.*` | `hash insert`, `hash find` |
| 11 | Smart pointer vs raw pointer | `LedgerService`, `SqliteDatabase`, `tests` | `Concept11SmartPointers.UseCountAndWeakPointerLock` | `make_unique vs make_shared` |

**Kiến thức bổ trợ (Bonus):** RAII, move semantics, `const` correctness, `optional`, `string_view`, `mutex`/`atomic`, data race và sanitizer.

---

## 6. Ba đoạn code khó cần nắm vững

**1. Hash table — In cấu trúc bucket (`bucket dump`)**

```
bucket_count = 8, size = 5, load_factor = 0.625
[2] -> ("tx-1", ...) -> ("tx-7", ...)   // collision
```

Hash table gồm một mảng các bucket kết hợp phép băm `hash(key) % bucket_count`. Khi có đụng độ (collision), bảng xử lý bằng kỹ thuật chaining (mỗi bucket là một `std::list`). Nếu vượt ngưỡng load factor, bảng tiến hành rehash: nhân đôi số lượng bucket và phân bổ lại toàn bộ phần tử. Hàm `dump()` in ra đúng định dạng trên để có thể quan sát trực tiếp collision bằng mắt thường.

**2. Vòng tham chiếu `shared_ptr` (cycle leak)**

```cpp
struct Node { std::shared_ptr<Node> next; };
auto a = std::make_shared<Node>();
auto b = std::make_shared<Node>();
a->next = b;  // use_count = 2
b->next = a;  // use_count = 2, không bao giờ về 0 -> rò rỉ bộ nhớ
```

Cách xử lý là chuyển một chiều tham chiếu sang `std::weak_ptr`. Khi cần truy cập, gọi `weak_ptr::lock()` để nhận về `shared_ptr` nếu đối tượng vẫn còn sống. Bài test sẽ đối chiếu `LiveCounter::alive()` trước và sau scope để chứng minh bằng số liệu cụ thể thay vì đánh giá cảm tính.

**3. TCP framing — Xử lý dính gói và rách gói**

```cpp
// Mỗi kết nối có một buffer riêng; chỉ xử lý khi đã nhận đủ header + body
auto end = buf.find("\r\n\r\n");
if (end == std::string::npos) return;             // rách header: đợi thêm dữ liệu
auto head = parse_headers(buf.substr(0, end));
auto need = end + 4 + head.contentLength;
if (buf.size() < need) return;                    // rách body: đợi thêm dữ liệu
handle(std::string_view{buf}.substr(0, need));
buf.erase(0, need);                               // dính gói: giữ lại phần dư cho bản tin sau
```

Ba lỗi thường gặp nhất khi lập trình TCP là: đem dữ liệu đi xử lý ngay khi `async_read_some` trả về dù gói tin chưa đủ, ngầm giả định một lần `read` tương ứng đúng một bản tin, và quên `erase` phần dữ liệu đã xử lý khi hai bản tin bị dính liền nhau.

---

## 7. Lộ trình 4 buổi

| Buổi | Nội dung thực hiện | Tiêu chí hoàn thành |
|---|---|---|
| 1 | Cấu hình CMake + presets + `domain` + `store` + `LedgerService` + bộ khung test | `no-deps` build và chạy `ctest` pass |
| 2 | `HashTable` + `Aggregator` + 11 unit test + `bench` + ASan | in ra bảng benchmark; ASan không báo lỗi |
| 3 | `pocketledger_sqlite` (SQLite3 C API) + Drogon 4 endpoint + `LedgerPlugin` + 2 advice | `pocketledger_sqlite_tests` pass; 4 route chạy qua `curl` và dữ liệu vẫn còn trong `pocketledger.db` sau khi khởi động lại |
| 4 | Mini-SIP TCP/UDP + 10 script kiểm thử lỗi + GDB/ASan | toàn bộ script pass; không crash hay rò rỉ bộ nhớ |

Nếu quỹ thời gian chỉ có 2 buổi, hãy tập trung hoàn thành buổi 1 và buổi 4 (phần lõi core và Mini-SIP).

---

## 8. Hạ tầng & công cụ

### 8.1 CMake — Hướng target (target-based) và preset

| Target | Loại | Thành phần | Phụ thuộc |
|---|---|---|---|
| `pocketledger_options` | INTERFACE | chuẩn C++17, các cờ cảnh báo | — |
| `pocketledger_core` | STATIC | domain, store, service, hash table, aggregator | `Threads` |
| `pocketledger_sip` | STATIC | phân tích bản tin + máy trạng thái (không socket) | chỉ `core` |
| `pocketledger_sqlite` | STATIC | `SqliteDatabase`, `SqliteAccountStore`, `SqliteTransactionStore` | `SQLite::SQLite3` + `core` |
| `pocketledger_http` | STATIC | 4 controller, codec, envelope, plugin, advice | `drogon` + `core` (+ `sqlite` tùy chọn) |
| `pocketledger_app` | EXECUTABLE | `main.cpp` + `config.json` | `http` |
| `pocketledger_asio` | EXECUTABLE | Mini-SIP TCP + UDP | `Boost::asio` + `sip` |
| `pocketledger_tests` | EXECUTABLE | 11 concept test (CTest) | chỉ `core` |
| `pocketledger_sip_tests` | EXECUTABLE | test framing + state machine (CTest) | chỉ `sip` |
| `pocketledger_sqlite_tests` | EXECUTABLE | test kết nối DB, CRUD & persistence trên `:memory:` và file `.db` (CTest) | chỉ `sqlite` |
| `pocketledger_bench` | EXECUTABLE | bảng số đo in ra terminal | chỉ `core` |
| `pocketledger_gdb_demo` | EXECUTABLE | chương trình tạo lỗi chủ đích cho GDB | chỉ `core` |

Vì `pocketledger_tests`, `pocketledger_sip_tests` và `pocketledger_bench` chỉ liên kết với các thư viện không có phụ thuộc ngoài, tất cả đều chạy được trong preset `no-deps`. Nếu ai đó vô tình `#include` header của `drogon/`, `boost/` hay `sqlite3.h` vào tầng `core` hay `sip`, bản build `no-deps` sẽ gãy ngay lập tức — **chính trình biên dịch là hàng rào bảo vệ kiến trúc.**

Checklist cấu hình:

- [ ] Chỉ sử dụng các lệnh `target_*`; không dùng `include_directories` hay `link_libraries` ở mức toàn cục.
- [ ] Khai báo chuẩn biên dịch bằng `target_compile_features(... cxx_std_17)`.
- [ ] `pocketledger_core` không `#include` `drogon/`, `boost/`, `sqlite3.h`, hay `json/json.h`.
- [ ] Dùng `find_package(Drogon QUIET)`, `find_package(Boost QUIET)` và `find_package(SQLite3 QUIET)`; nếu thiếu thư viện thì in thông báo `STATUS` rồi bỏ qua target tương ứng, tuyệt đối không để phát sinh `FATAL_ERROR`.
- [ ] Hỗ trợ các tùy chọn `BUILD_HTTP`, `BUILD_NET`, `BUILD_SQLITE`, `BUILD_TESTS`, `BUILD_BENCH`, `ENABLE_ASAN`, `ENABLE_TSAN`.
- [ ] Định nghĩa các preset `debug`, `release`, `asan`, `tsan`, `no-deps`.
- [ ] Tích hợp CTest, `install(TARGETS ...)` và xuất `compile_commands.json`.
- [ ] Build tách biệt khỏi thư mục mã nguồn (out-of-source) tại `build/<preset>`.

```bash
cmake --preset no-deps && cmake --build --preset no-deps && ctest --preset no-deps
cmake --preset asan   && cmake --build --preset asan
```

**Tiêu chí đạt:** máy không cài Boost/Drogon vẫn build và chạy test bình thường; bản build `asan` chạy sạch lỗi; giải thích rõ được sự khác nhau giữa `INTERFACE` và `STATIC`, phạm vi `PUBLIC`/`PRIVATE`/`INTERFACE`, cũng như vai trò của CMake preset.

### 8.2 GDB — Lỗi chủ đích và nhật ký gỡ lỗi thực tế

Target `pocketledger_gdb_demo` cung cấp các tùy chọn gây lỗi có chủ đích gồm: `--div` (SIGFPE), `--null` (SIGSEGV), `--throw`, `--oob`, cùng tùy chọn `--clean` phục vụ CTest. Kèm theo đó là tệp `DEBUGGING.md` lưu lại kết quả gỡ lỗi thực tế.

Sáu bài thực hành cần nắm: bộ lệnh cơ bản (`break`/`run`/`bt`/`frame`/`info locals`/`print`); breakpoint có điều kiện (conditional breakpoint); `watch`; `catch throw`; phân tích core dump; và giao diện trực quan `gdb -tui`.

### 8.3 Mini-SIP — Tiêu chí nghiệm thu

```bash
pocketledger_asio --tcp-port 5070 --udp-port 5071 \
  --timeout 30 --linger 32 --conn-idle 30 --ring-delay 200 --threads 2
```

Từng kịch bản dưới đây phải được kiểm chứng bằng một script riêng:

| Script | Dữ liệu gửi đi | Kết quả kỳ vọng |
|---|---|---|
| `scripts/sip_udp_ok.sh` | `INVITE → ACK → BYE` qua UDP | nhận `100`, `180`, `200`, sau đó nhận `200` cho `BYE` |
| `scripts/sip_tcp_split.sh` | chia một gói `INVITE` thành 3 lần ghi, có `sleep` xen giữa | vẫn nhận đủ `180`/`200` (xử lý tốt rách gói) |
| `scripts/sip_tcp_sticky.sh` | gộp 2 gói `INVITE` dính liền trong 1 lần ghi | tạo ra 2 dialog độc lập (xử lý tốt dính gói) |
| `scripts/sip_reinvite.sh` | `INVITE → ACK → re-INVITE` | trả `200 OK`, trạng thái vẫn là `Established`, `lastSeen` được cập nhật |
| `scripts/sip_2xx_retransmit.sh` | gửi `INVITE` nhưng **không** gửi `ACK` | thấy `200` lặp lại theo nhịp `T1, 2·T1, 4·T1…`; khi gửi `ACK` thì dừng hẳn |
| `scripts/sip_cancel_487.sh` | gửi `INVITE` rồi gửi `CANCEL` | trả `200` cho `CANCEL` + `487` cho `INVITE`; phía client `ACK` gói `487` |
| `scripts/sip_malformed.sh` | thiếu `Call-ID`, `Content-Length` âm hoặc > 64 KiB, dữ liệu rác | tất cả đều trả `400`, server vẫn hoạt động bình thường |
| `scripts/sip_slowloris.sh` | gửi nhỏ giọt header, không gửi `\r\n\r\n` | ngắt kết nối khi chạm ngưỡng 8 KiB hoặc `--conn-idle`, RAM không tăng bất thường |
| `scripts/sip_drop.sh` | gửi `INVITE` rồi bỏ qua `BYE` | session tồn tại đến hết `--timeout`, sau đó bị `swept` |
| `scripts/sip_burst.sh` | gửi 100 cuộc gọi đồng thời (viết bằng Python) | không crash, số liệu thống kê khớp chính xác |

**Tiêu chí đạt:** cả 10 script đều trả về mã thoát `0`; chạy lại dưới ASan không phát sinh rò rỉ bộ nhớ; gắn `gdb -p` quan sát thấy session `TERMINATED` được giữ đúng thời gian `--linger` rồi mới bị xóa; cơ chế gửi lại `200 OK` dừng ngay lập tức khi nhận `ACK`; đồng thời giải thích trôi chảy về `io_context`, vòng đời buffer, `strand` vs `mutex`, hàng đợi ghi (write queue) và sự khác biệt giữa TCP với UDP.

### 8.4 Các hạng mục nhẹ, dễ hoàn thiện

| Hạng mục | Artifact | Nội dung có thể trình bày |
|---|---|---|
| Docker | `Dockerfile` multi-stage | Docker, multi-stage build |
| CI | `.github/workflows/ci.yml` (build + CTest + ASan) | GitHub Actions |

Không mở rộng sang Terraform, Ansible, k6, Postman hay microservices.

---

## 9. Build & chạy

**Chỉ build phần lõi (không cần thư viện ngoài, chỉ cần trình biên dịch)**

```bash
cmake --preset no-deps && cmake --build --preset no-deps && ctest --preset no-deps
./build/no-deps/pocketledger_bench
```

**Windows (MSVC + vcpkg, dùng để build Drogon + SQLite3)**

```powershell
git clone https://github.com/microsoft/vcpkg D:\vcpkg
D:\vcpkg\bootstrap-vcpkg.bat
D:\vcpkg\vcpkg install drogon boost-asio sqlite3 --triplet x64-windows

cmake -B build -S . `
  -DCMAKE_TOOLCHAIN_FILE=D:/vcpkg/scripts/buildsystems/vcpkg.cmake
cmake --build build --config Release
build\Release\PocketLedger.exe    # http://localhost:8848 (kết nối pocketledger.db)
```

**Windows (MinGW, dùng cho Mini-SIP với bộ header Boost)**

```powershell
cmake -B build/net -S . -G Ninja `
  -DBUILD_HTTP=OFF -DBUILD_NET=ON `
  -DBOOST_ROOT=D:/boost_1_86_0
cmake --build build/net
./build/net/pocketledger_asio.exe --tcp-port 5070 --udp-port 5071
```

**Linux / WSL (SQLite3, ASan, TSan)**

```bash
sudo apt install libjsoncpp-dev uuid-dev zlib1g-dev libssl-dev libboost-dev libsqlite3-dev sqlite3
cmake --preset asan && cmake --build --preset asan && ctest --preset asan

# Kiểm tra trực tiếp dữ liệu trong file SQLite3 sau khi chạy API hoặc test
sqlite3 pocketledger.db "SELECT * FROM accounts; SELECT * FROM transactions;"
```

**Docker**

```bash
docker build -t pocketledger .
docker run --rm -p 8848:8848 pocketledger
curl http://127.0.0.1:8848/api/health
```

CI chạy đúng các lệnh preset `no-deps` và `asan`, sau đó build Docker image và
gọi thử route health.

---

## 10. Kịch bản demo & tự kiểm tra

**Kịch bản demo trong 2 phút:**

1. Chạy `ctest` → toàn bộ 11 bài test khái niệm, bài test SIP và bài test SQLite3 (`pocketledger_sqlite_tests`) đều pass và hiển thị rõ tên từng test.
2. Chạy `pocketledger_bench` → in bảng so sánh hiệu năng `vector`/`map`/`hash`/`thread` trực tiếp trên máy đang chạy.
3. Tạo ví và giao dịch qua API (`POST /api/accounts`, `POST /api/transactions`) rồi kiểm tra trực tiếp bằng `sqlite3 pocketledger.db` (hoặc khởi động lại server và gọi `GET /api/accounts/:id`) để thấy dữ liệu được lưu thật xuống DB.
4. Chạy `scripts/sip_udp_ok.sh` → quan sát trọn vẹn luồng `100 → 180 → 200 → ACK → BYE` theo đúng thứ tự.
5. Chạy `scripts/sip_2xx_retransmit.sh` → thấy gói `200` lặp lại cho đến khi gửi `ACK`; tiếp theo chạy `sip_cancel_487.sh` → thấy trả `200` cho `CANCEL` cùng `487` cho `INVITE`.
6. Chạy `scripts/sip_slowloris.sh` → kết nối bị ngắt đúng ngưỡng 8 KiB / `--conn-idle` và mức RAM giữ ổn định; chạy `sip_tcp_split.sh` → bản tin bị xé lẻ vẫn được ráp và xử lý chính xác.
7. Chạy lại toàn bộ dưới ASan/TSan để xác nhận không xảy ra crash hay rò rỉ bộ nhớ.

**Danh sách tự kiểm tra** (trả lời gọn trong ≤ 60 giây cho mỗi ý, kèm ví dụ thực tế từ dự án):

- [ ] Vẽ lại call flow `INVITE → 100 → 180 → 200 → ACK`; giải thích vì sao `ACK` không có response và tuyệt đối không được trả `481`.
- [ ] Phân biệt transaction với dialog; giải thích vì sao `CANCEL` trả `200` cho `CANCEL` đồng thời trả `487` cho `INVITE`.
- [ ] Giải thích vì sao `2xx` do tầng TU gửi lại (so với Timer G/H) và vì sao cần giữ trạng thái `TERMINATED` thêm khoảng `--linger` ≈ `64·T1` (Timer J).
- [ ] Trình bày khóa định danh dialog gồm `Call-ID` + `from-tag` + `to-tag`; giải thích tình huống cùng `Call-ID` nhưng khác tag là forking.
- [ ] So sánh `unique_ptr`, `shared_ptr`, `weak_ptr` cùng chi phí đi kèm và cơ chế gây rò rỉ do vòng tham chiếu (cycle leak).
- [ ] So sánh độ phức tạp của `map` `O(log N)` với `unordered_map` `O(1)` trung bình.
- [ ] Có thể tự viết lại `HashTable::insert` và logic `rehash` từ trí nhớ.
- [ ] Giải thích cơ chế `deferred` policy của `std::async` và điểm khác nhau giữa `std::thread` với `std::async`.
- [ ] Trình bày thứ tự khởi tạo biến thành viên trong class và các bẫy hay gặp ở danh sách khởi tạo (initializer list).
- [ ] Giải thích vì sao destructor của lớp cơ sở phải là `virtual` và hiện tượng cắt cụt đối tượng (object slicing).
- [ ] So sánh `vector` và `array` dưới góc độ cấp phát lại bộ nhớ (realloc) và tính cục bộ của bộ nhớ đệm (cache locality).
- [ ] Phân biệt lambda capture theo giá trị (by value) và theo tham chiếu (by ref).
- [ ] Giải thích bài toán TCP framing: dính gói, rách gói và lý do cần đến trường `Content-Length`.
- [ ] Trình bày cách phòng chống tấn công slowloris bằng giới hạn header 8 KiB, `--conn-idle` và giới hạn body.
- [ ] So sánh `strand` với `mutex`, vai trò của hàng đợi ghi (write queue) và lý do không được giữ `string_view` sau khi gọi `buffer.erase`.
- [ ] Vì controller trong Drogon là singleton, trạng thái của từng request phải được lưu ở đâu?
- [ ] Cách dùng RAII (`unique_ptr` + custom deleter) để quản lý `sqlite3*`/`sqlite3_stmt*`, tác dụng của prepared statement, `PRAGMA foreign_keys`/`WAL` và lý do `SqliteStore` cài đặt `IStore` mà không làm `pocketledger_core` phụ thuộc vào `sqlite3.h`.

---

## 11. Cách trình bày đúng phạm vi & cấu trúc dự án

**Những điểm nên nhấn mạnh** (sau khi đã hoàn thiện):

- "Xây dựng thư viện lõi quản lý sổ chi tiêu bằng C++17 với 11 module khái niệm, mỗi module đều có unit test riêng; các khái niệm đo được hiệu năng đều in kết quả benchmark trực tiếp ra terminal."
- "Phát triển máy chủ chẩn đoán Mini-SIP trên Boost.Asio bám sát call flow chuẩn RFC 3261: `INVITE → 100 → 180 → 200 → ACK`, không phản hồi `ACK`, xử lý `CANCEL` trả `200` + `487`, hỗ trợ `re-INVITE` hợp lệ, gửi lại `2xx` cho tới khi nhận `ACK` và định danh dialog bằng `Call-ID` cùng hai tag."
- "Triển khai cơ chế tách gói theo `Content-Length` cho TCP (xử lý dính gói và rách gói) kết hợp giới hạn header 8 KiB, body 64 KiB và idle timeout theo từng kết nối để chống slowloris; bảo vệ socket bằng `strand` và hàng đợi ghi riêng."
- "Kiểm chứng khả năng chịu lỗi thông qua 10 script (bản tin lỗi, rách gói, dính gói, slowloris, retransmit, `CANCEL 487`, rớt gói, burst), kiểm tra bộ nhớ bằng ASan/UBSan và thực hành gỡ lỗi bằng GDB."
- "Tích hợp Drogon với 4 endpoint CRUD, dùng plugin làm composition root và sử dụng advice để gắn `requestId` cũng như đo thời gian xử lý."
- "Kết nối cơ sở dữ liệu SQLite3 trực tiếp qua C API (`pocketledger_sqlite`) cài đặt `IAccountStore`/`ITransactionStore`: bọc handle bằng RAII, truy vấn bằng prepared statement, bật `WAL`/`FOREIGN KEY` và đảm bảo nguyên tử bằng SQL transaction mà không làm tầng core phụ thuộc vào `sqlite3.h`."

**Những điều không nên đề cập** (khi chưa thực hiện): microservices, message queue, Redis/Postgres, Terraform/Ansible, "high-throughput", hay "giảm X% latency".

**Cấu trúc thư mục**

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
│   ├── sqlite/{sqlite_db.hpp,sqlite_store.hpp}
│   ├── http/{codec.hpp,envelope.hpp,plugin.hpp}
│   └── concurrency/concurrency.hpp
├── src/
│   ├── main.cpp
│   ├── app/ledger_service.cpp
│   ├── core/{aggregator.cpp,instrumentation.cpp}
│   ├── store/store.cpp
│   ├── sip/{message.cpp,session.cpp}
│   ├── sqlite/{sqlite_db.cpp,sqlite_store.cpp}
│   ├── net/{sip_main.cpp,sip_server.cpp,sip_server.hpp}
│   ├── http/{codec.cpp,envelope.cpp,plugin.cpp,controllers/*.cpp}
│   └── bench/main.cpp
├── debug/gdb_demo.cpp
├── scripts/{http_api.sh,sip_common.sh,sip_tool.py,
│            sip_udp_ok.sh,sip_tcp_split.sh,sip_tcp_sticky.sh,
│            sip_reinvite.sh,sip_2xx_retransmit.sh,sip_cancel_487.sh,
│            sip_malformed.sh,sip_slowloris.sh,sip_drop.sh,sip_burst.sh}
├── tests/{test_aggregator.cpp,test_concepts.cpp,test_concepts_extra.cpp,
│           test_concurrency.cpp,test_core.cpp,test_hash_table.cpp,
│           test_instrumentation.cpp,test_sip.cpp,test_sip_session.cpp,
│           test_sqlite.cpp}
├── .github/workflows/ci.yml
├── DEBUGGING.md
└── ASIO_NOTES.md
```
