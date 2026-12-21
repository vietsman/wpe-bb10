// URL field and navigation controls.

import { post } from './bridge.js';
import * as tabs from './tabs.js';

let input;
let go;
let clear;
let back;
let forward;
let reload;
let security;
let progress;

function normalize(value) {
    const text = value.trim();
    if (!text)
        return '';
    // Plain host or words become a search; anything with a scheme is a URL.
    if (/^[a-z][a-z0-9+.-]*:/i.test(text))
        return text;
    if (text.includes('.') && !text.includes(' '))
        return 'https://' + text;
    return 'https://www.bing.com/search?q=' + encodeURIComponent(text);
}

function submit() {
    const url = normalize(input.value);
    if (!url)
        return;
    try {
        const tab = tabs.active();
        if (tab)
            tabs.load(tab.id, url);
        else
            tabs.create(url);
    } catch (error) {
        console.error('brochure: submit failed: ' + error);
    }
    input.blur();
}

function sync() {
    const tab = tabs.active();
    if (tab && tab.url && document.activeElement !== input)
        input.value = tab.url;
    clear.hidden = !input.value;
    if (back)
        back.disabled = !tab || !tab.canBack;
    if (forward)
        forward.disabled = !tab || !tab.canForward;
    const title = document.getElementById('title-bar-title');
    if (title)
        title.textContent = tab ? (tab.title || tab.url || '') : '';

    const loading = !!(tab && tab.loading);
    if (reload) {
        reload.textContent = loading ? '\u2715' : '\u21BB';
        reload.setAttribute('aria-label', loading ? 'Stop' : 'Reload');
    }
    if (progress) {
        progress.hidden = !loading;
        progress.style.width = loading ? Math.round((tab.progress || 0) * 100) + '%' : '0%';
    }
    if (security) {
        const secure = !!(tab && /^https:/i.test(tab.url || ''));
        security.hidden = !secure;
        security.textContent = secure ? '\uD83D\uDD12' : '';
    }
}

export function initNavigation() {
    input = document.getElementById('url');
    go = document.getElementById('go');
    clear = document.getElementById('clear');
    back = document.getElementById('back');
    forward = document.getElementById('forward');
    reload = document.getElementById('reload');
    security = document.getElementById('security');
    progress = document.getElementById('progress');
    if (!input || !go)
        return;

    go.addEventListener('click', submit);
    input.addEventListener('keydown', (event) => {
        if (event.key === 'Enter') {
            event.preventDefault();
            submit();
        }
    });
    input.addEventListener('input', () => {
        clear.hidden = !input.value;
    });
    input.addEventListener('focus', () => {
        input.select();
    });
    clear.addEventListener('click', () => {
        input.value = '';
        clear.hidden = true;
        input.focus();
    });
    back.addEventListener('click', () => {
        const tab = tabs.active();
        if (tab)
            post('goBack', tab.id);
    });
    forward.addEventListener('click', () => {
        const tab = tabs.active();
        if (tab)
            post('goForward', tab.id);
    });
    if (reload) {
        reload.addEventListener('click', () => {
            const tab = tabs.active();
            if (!tab)
                return;
            post(tab.loading ? 'stop' : 'reload', tab.id);
        });
    }
    tabs.onChange(sync);
    sync();
}
