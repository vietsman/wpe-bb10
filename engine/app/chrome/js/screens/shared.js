// Shared pieces for full-page screens.

import { close } from '../screens.js';

export function screenHeader(title) {
    const header = document.createElement('header');
    header.className = 'screen-header';

    const back = document.createElement('button');
    back.type = 'button';
    back.className = 'screen-back';
    back.textContent = '\u2039';
    back.setAttribute('aria-label', 'Back');
    back.addEventListener('click', close);
    header.append(back);

    const heading = document.createElement('h1');
    heading.textContent = title;
    header.append(heading);
    return header;
}

export function emptyState(text) {
    const p = document.createElement('p');
    p.className = 'screen-empty';
    p.textContent = text;
    return p;
}
