// server.js - 手機授權與遙控伺服器，只用 Node.js 內建功能，不需要 npm install
//
//   手機    GET  /api/status     讀取家中狀態
//           POST /api/authorize  同意解鎖
//           POST /api/deny       拒絕解鎖
//           POST /api/command    遙控，內容為 {"command": "door_close"}
//   中控台  POST /api/console    上傳狀態，並取回授權結果與手機指令（每 0.12 秒輪詢）

const http = require("http");
const fs = require("fs");
const path = require("path");

const PORT = 8080;
const COMMANDS = [
  "mode_home", "mode_theater", "mode_away",
  "door_open", "door_close", "lock",
  "alarm_on", "alarm_off",
];

let auth = "idle"; // idle、pending、authorized、denied
let status = null; // 中控台最後一次上傳的狀態
let lastSeen = 0;  // 中控台最後一次連線的時間
let commands = []; // 等待中控台執行的指令

// 處理一個 API 請求，回傳 [HTTP 狀態碼, 要回覆的資料]
function handle(url, body) {
  const online = Date.now() - lastSeen < 3000;

  if (url === "/api/console") {
    if (body.reset) auth = "idle";
    if (body.ask) auth = "pending";
    if (!online) commands = []; // 中控台剛連上，不執行斷線前留下的指令
    status = body.status;
    lastSeen = Date.now();
    const waiting = commands;
    commands = [];
    return [200, { auth, commands: waiting }];
  }
  if (url === "/api/status") return [200, { online, auth, status }];
  if (!online) return [503, { error: "中控台沒有連線" }];

  if (url === "/api/authorize" || url === "/api/deny") {
    if (auth !== "pending") return [409, { error: "目前沒有等待授權的請求" }];
    auth = url === "/api/authorize" ? "authorized" : "denied";
    return [200, { auth }];
  }
  if (url === "/api/command") {
    if (!COMMANDS.includes(body.command)) return [400, { error: "沒有這個指令" }];
    commands.push(body.command);
    return [200, { ok: true }];
  }
  return [404, { error: "找不到這個網址" }];
}

http.createServer((req, res) => {
  if (req.url === "/") {
    res.writeHead(200, { "Content-Type": "text/html; charset=utf-8" });
    fs.createReadStream(path.join(__dirname, "public", "index.html")).pipe(res);
    return;
  }

  let text = "";
  req.on("data", (part) => {
    text += part;
    if (text.length > 10000) req.destroy();
  });
  req.on("end", () => {
    let code = 400;
    let reply = { error: "資料格式錯誤" };
    try {
      // 只有讀取狀態可以用 GET，其他動作都必須是 POST
      if (req.method === "POST" || req.url === "/api/status") {
        [code, reply] = handle(req.url, JSON.parse(text || "{}"));
      }
    } catch (error) {
      console.error(error.message);
    }
    res.writeHead(code, { "Content-Type": "application/json; charset=utf-8", Connection: "close" });
    res.end(JSON.stringify(reply));
  });
}).listen(PORT, () => console.log(`手機請開啟 http://<TX2 的 IP>:${PORT}`));
