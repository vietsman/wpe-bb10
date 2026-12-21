// Usage: node cdp-shot.js <ws-url> <out.png>
const [wsUrl, out] = process.argv.slice(2);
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
  const result = await send('Page.captureScreenshot', { format: 'png' });
  require('fs').writeFileSync(out, Buffer.from(result.data, 'base64'));
  console.log('saved', out);
  process.exit(0);
});
