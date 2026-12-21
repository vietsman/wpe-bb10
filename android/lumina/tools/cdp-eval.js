// Usage: node cdp-eval.js <ws-url> '<js expression>'
const [wsUrl, expression] = process.argv.slice(2);
const socket = new WebSocket(wsUrl);
let id = 0;
const pending = {};
function send(method, params) {
  return new Promise((resolve) => {
    const msgId = ++id;
    pending[msgId] = resolve;
    socket.send(JSON.stringify({ id: msgId, method, params: params || {} }));
  });
}
socket.addEventListener('message', (event) => {
  const message = JSON.parse(event.data);
  if (message.id && pending[message.id]) {
    pending[message.id](message.result);
    delete pending[message.id];
  }
});
socket.addEventListener('open', async () => {
  const result = await send('Runtime.evaluate', { expression, returnByValue: true, awaitPromise: true });
  console.log(JSON.stringify(result.result ? result.result.value : result));
  process.exit(0);
});
