// Bridge to the native shell.
//
// The shell registers the "brochure" script message handler.
// Outgoing: post(method, ...args) -> native.
// Incoming: the native side evaluates
//   window.brochureReply(<kind>, <json>)
// which is routed to onReply(kind) listeners here.

const listeners = new Map();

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

export function onReply(kind, callback) {
    if (!listeners.has(kind))
        listeners.set(kind, []);
    listeners.get(kind).push(callback);
}

window.brochureReply = function (kind, payload) {
    window.__reply = { kind, payload };
    const callbacks = listeners.get(kind);
    if (callbacks) {
        for (const callback of callbacks)
            callback(payload);
    }
};
