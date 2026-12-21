// Find-on-page bar. Sends find requests to the active tab's engine view.

import { post } from './bridge.js';
import * as tabs from './tabs.js';

let bar;
let input;

function search(forward) {
    const text = input.value.trim();
    if (!text) {
        hide();
        return;
    }
    post('find', text, forward ? 1 : 0);
}

export function show() {
    bar.hidden = false;
    input.focus();
    input.select();
    document.documentElement.dataset.find = 'open';
}

export function hide() {
    bar.hidden = true;
    post('find', '', 1);
    document.documentElement.dataset.find = 'closed';
}

export function init() {
    bar = document.getElementById('find-bar');
    input = document.getElementById('find-input');
    document.getElementById('find-next').addEventListener('click', () => search(true));
    document.getElementById('find-prev').addEventListener('click', () => search(false));
    document.getElementById('find-close').addEventListener('click', hide);
    input.addEventListener('keydown', (event) => {
        if (event.key === 'Enter') {
            event.preventDefault();
            search(true);
        } else if (event.key === 'Escape') {
            event.preventDefault();
            hide();
        }
    });
    tabs.onChange(() => {
        if (!bar.hidden && !tabs.active())
            hide();
    });
}
