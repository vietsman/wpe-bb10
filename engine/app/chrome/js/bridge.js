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
