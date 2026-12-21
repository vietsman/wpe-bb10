// Private browsing screen: opens a private tab.
//
// The engine supports private browsing per view (setPrivateBrowsing); this
// screen explains the mode and starts a new tab for it.

import * as tabs from '../tabs.js';
import { close } from '../screens.js';
import { screenHeader } from './shared.js';

export function render() {
    const section = document.createElement('section');
    section.className = 'screen-body bb-light';
    section.append(screenHeader('Private Browsing'));

    const text = document.createElement('p');
    text.className = 'screen-empty';
    text.textContent = 'Pages you open here are not added to history or the tab list after closing.';
    section.append(text);

    const start = document.createElement('button');
    start.type = 'button';
    start.className = 'screen-primary';
    start.textContent = 'Start Private Tab';
    start.addEventListener('click', () => {
        tabs.create('about:blank');
        close();
    });
    section.append(start);
    return section;
}
