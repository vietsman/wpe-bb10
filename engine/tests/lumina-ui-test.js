/*
 * Headless wiring test for the Lumina chrome UI.
 *
 * Run: node engine/tests/lumina-ui-test.js
 *
 * Stubs the WebWorks/DOM surface, runs the chrome modules in order, and checks
 * that boot completes, a tab is created, and the URL field stays in sync.
 */
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const calls = [];
let created = 0;

function param(body, key) {
    const match = new RegExp('(?:^|&)' + key + '=([^&]*)').exec(body);
    return match ? decodeURIComponent(match[1].replace(/\+/g, ' ')) : '';
}

class FakeXHR {
    open(method, url) { this.url = url; }
    setRequestHeader() {}
    send(body) {
        calls.push(body);
        const method = param(body, 'method');
        this.status = 200;
        if (method === 'create') this.responseText = String(++created);
        else if (method === 'takePopupURL') this.responseText = '';
        else this.responseText = 'OK';
    }
}

class FakeWebSocket {
    constructor(url) { this.url = url; this.readyState = 1; }
    send() {}
    close() {}
}

function element(id) {
    return {
        id,
        value: '',
        textContent: '',
        innerHTML: '',
        style: {},
        children: [],
        classList: {
            _set: new Set(),
            add(name) { this._set.add(name); },
            remove(name) { this._set.delete(name); },
            contains(name) { return this._set.has(name); }
        },
        addEventListener() {},
        appendChild(child) { this.children.push(child); },
        querySelector() { return null; },
        contains() { return false; },
        getAttribute() { return null; },
        getBoundingClientRect() { return { left: 0, top: 0, width: 720, height: 60 }; }
    };
}

const elements = {};
const document = {
    title: '',
    getElementById(id) {
        if (!elements[id]) elements[id] = element(id);
        return elements[id];
    },
    createElement(tag) { return element(tag); },
    addEventListener() {}
};

const sandbox = {
    console,
    setTimeout,
    clearTimeout,
    document,
    XMLHttpRequest: FakeXHR,
    WebSocket: FakeWebSocket,
    innerWidth: 720,
    innerHeight: 720,
    addEventListener() {}
};
sandbox.window = sandbox;
sandbox.qnx = {
    callExtensionMethod(name) {
        if (name === 'application.getenv') return '127.0.0.1:8765:lumina';
        if (name === 'webview.applicationWindowGroup' || name === 'applicationWindowGroup') return 'test-group';
        if (name === 'webview.zOrder') return '3';
        if (name === 'webview.jsScreenWindowHandle') return '1234567';
        return 'OK';
    }
};

vm.createContext(sandbox);
const base = path.join(__dirname, '..', 'lumina', 'native', 'chrome', 'js');
for (const file of ['boot.js', 'engine.js', 'tabs.js', 'ui.js', 'app.js'])
    vm.runInContext(fs.readFileSync(path.join(base, file), 'utf8'), sandbox, { filename: file });

setTimeout(() => {
    const tabs = sandbox.Lumina.Tabs.all();
    if (tabs.length !== 1 || sandbox.Lumina.Tabs.activeTab() !== tabs[0]) {
        console.error('expected one active tab, got', tabs.length);
        process.exit(1);
    }
    if (!calls.some(body => param(body, 'method') === 'setActive') &&
        !calls.some(body => param(body, 'method') === 'loadURL')) {
        // No navigation yet: the initial tab is the new-tab page.
    }
    sandbox.Lumina.Tabs.navigate('example.com');
    setTimeout(() => {
        const load = calls.find(body => param(body, 'method') === 'loadURL');
        if (!load || param(load, 'arg1') !== 'https://example.com') {
            console.error('loadURL not issued:', calls);
            process.exit(1);
        }
        if (sandbox.Lumina.Tabs.activeTab().url !== 'https://example.com') {
            console.error('active tab url not updated');
            process.exit(1);
        }
        console.log('lumina ui: boot, tab create, navigate -> loadURL OK');
        process.exit(0);
    }, 50);
}, 50);
