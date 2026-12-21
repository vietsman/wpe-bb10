// Bridge to the native shell.
//
// The shell registers the "brochure" script message handler and forwards
// messages to the bb10-engine control API. One-way for Phase 1; replies will
// come back through window.brochureReply.

function handler() {
    const webkit = window.webkit;
    if (!webkit || !webkit.messageHandlers || !webkit.messageHandlers.brochure)
        return null;
    return webkit.messageHandlers.brochure;
}

export function post(method, ...args) {
    const target = handler();
    if (!target)
        throw new Error('brochure bridge unavailable');
    target.postMessage({ method, args });
}

export function available() {
    return handler() !== null;
}

// Native -> JS replies. The shell evaluates
//   window.brochureReply && window.brochureReply('pong', [...])
// after handling a message.
let replyHandler = null;

export function onReply(callback) {
    replyHandler = callback;
}

window.brochureReply = function (kind, payload) {
    window.__reply = { kind, payload };
    if (replyHandler)
        replyHandler(kind, payload);
};
