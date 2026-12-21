// Tab model: one entry per engine view. The native side owns the engine
// views; this module keeps the UI list in sync with them.

import { post, onReply } from './bridge.js';
import * as store from './store.js';

const tabs = [];
let activeId = 0;
const listeners = new Set();
const recordedUrls = new Map();

function notify() {
    window.__tabs = tabs.map((tab) => ({ ...tab, active: tab.id === activeId }));
    for (const listener of listeners)
        listener(tabs, activeId);
}

export function onChange(listener) {
    listeners.add(listener);
}

export function all() {
    return tabs.slice();
}

export function active() {
    return tabs.find((tab) => tab.id === activeId) || null;
}

export function activeTabId() {
    return activeId;
}

function upsert(tab) {
    if (!tab || !tab.id)
        return;
    const state = tab.state || {};
    const flat = {
        id: tab.id,
        active: !!tab.active,
        url: state.url || '',
        title: state.title || '',
        loading: !!state.loading,
        progress: state.progress || 0,
        canBack: !!state.canGoBack,
        canForward: !!state.canGoForward,
    };
    const index = tabs.findIndex((existing) => existing.id === flat.id);
    const previous = index === -1 ? null : tabs[index];
    if (index === -1)
        tabs.push(flat);
    else
        tabs[index] = flat;
    if (flat.active)
        activeId = flat.id;
    // Record a finished navigation once per URL.
    if (flat.active && flat.url && !flat.loading && (!previous || previous.url !== flat.url))
        store.addHistory(flat.url, flat.title);
    notify();
}

export function create(url) {
    post('createTab', url || '');
}

export function close(id) {
    post('closeTab', id);
    const index = tabs.findIndex((tab) => tab.id === id);
    if (index !== -1)
        tabs.splice(index, 1);
    if (activeId === id)
        activeId = tabs.length ? tabs[0].id : 0;
    notify();
    // The native list is authoritative; reconcile after the close.
    post('listTabs');
}

export function activate(id) {
    if (id === activeId)
        return;
    activeId = id;
    post('activateTab', id);
    notify();
}

export function load(id, url) {
    post('loadURL', id, url);
}

export function refresh() {
    post('listTabs');
}

export function init() {
    onReply('tabCreated', (tab) => {
        upsert(tab);
    });
    onReply('tabList', (list) => {
        if (!Array.isArray(list))
            return;
        for (const tab of list)
            upsert(tab);
    });
    onReply('tabState', (tab) => {
        upsert(tab);
    });
}
