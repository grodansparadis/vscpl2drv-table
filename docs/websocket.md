# Websocket interface

With the websocket interface on, a web page or a program can send the [commands](./commands.md) and get each new value of the tables it follows as it comes. The answers have no size limit: a `get` of a week of values comes in one message.

```json
"websocket" : {
  "enable" : true,
  "url" : "ws://127.0.0.1:8886",
  "path" : "/tables",
  "token" : "a long random text"
}
```

| Option | Default | Description |
|--------|---------|-------------|
| `enable` | `false` | Start the websocket server. |
| `url` | `ws://127.0.0.1:8886` | Where it listens. `ws://0.0.0.0:8886` for all networks. `wss://` for TLS. |
| `path` | `/tables` | The path of the websocket. |
| `token` | | If set, a client must give it: `Authorization: Bearer <token>`, or `?token=<token>` in the URL (web browsers can not set headers). Without it the client gets HTTP 401. |
| `certificate` | | For `wss://`: the certificate (PEM file). |
| `key` | | For `wss://`: its private key (PEM file). |

The server is built into the driver (mongoose, with its own TLS: no OpenSSL needed). It listens on 127.0.0.1 by default, so only programs on the same computer can connect. If it listens on a network, set a `token` (the driver warns in the log if there is none) and use `wss://` if the network is not your own.

A certificate for testing:

```bash
openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 3650 \
  -subj "/CN=vscp-tables" -keyout key.pem -out cert.pem
```

## Messages

Each message to the server is a JSON command and each answer is a JSON message, in the same order. The commands are those of [Commands](./commands.md), and

| `op` | Options | |
|------|---------|--|
| `subscribe` | `tables`: a list of names, or `"*"` for all | Send each new value of these tables. The answer has `tables`: all the tables followed. |
| `unsubscribe` | `tables`: a list of names, or `"*"` | Stop. |

A new value comes as

```json
{ "op" : "value", "table" : "outdoor-temperature", "time" : 1797416990.25, "value" : -2.4 }
```

as soon as the driver has it, before it is written to the database. A client that does not read its messages gets no new values after 4 MB is waiting for it (the answers to its commands still come).

## A web page

```html
<!DOCTYPE html>
<html>
<body>
<p>Outdoor: <span id="now">-</span> °C, today <span id="min">-</span> to <span id="max">-</span> °C</p>
<script>
const ws = new WebSocket("ws://127.0.0.1:8886/tables?token=a%20long%20random%20text");
const table = "outdoor-temperature";

ws.onopen = () => {
  ws.send(JSON.stringify({ op: "stats", table: table, from: new Date().toLocaleDateString("sv") }));
  ws.send(JSON.stringify({ op: "last", table: table }));
  ws.send(JSON.stringify({ op: "subscribe", tables: [ table ] }));
};

ws.onmessage = (msg) => {
  const m = JSON.parse(msg.data);
  if (m.result === "error") { console.log(m.error); return; }
  if (m.op === "stats" && m.count) {
    document.getElementById("min").textContent = m.min;
    document.getElementById("max").textContent = m.max;
  }
  if (m.op === "last" && m.rows.length) document.getElementById("now").textContent = m.rows[0][1];
  if (m.op === "value") document.getElementById("now").textContent = m.value;
};
</script>
</body>
</html>
```

`from` here is today's local date (YYYY-MM-DD), so the day starts at local midnight. For a diagram, `buckets` gives a point each interval: `{ op: "buckets", table: table, from: "-7d", interval: "1h", align: true }`.

## Python

```python
import asyncio, json, websockets   # pip install websockets

async def main():
    async with websockets.connect("ws://127.0.0.1:8886/tables",
                                  additional_headers={"Authorization": "Bearer a long random text"}) as ws:
        await ws.send(json.dumps({"op": "get", "table": "outdoor-temperature", "from": "-1h"}))
        answer = json.loads(await ws.recv())
        for t, v in answer["rows"]:
            print(t, v)
        await ws.send(json.dumps({"op": "subscribe", "tables": "*"}))
        while True:
            print(json.loads(await ws.recv()))

asyncio.run(main())
```

[filename](./bottom-copyright.md ':include')
