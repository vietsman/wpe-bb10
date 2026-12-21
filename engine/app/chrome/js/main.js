// Chrome entry point.

import { available } from './bridge.js';
import * as tabs from './tabs.js';
import { initNavigation } from './navigation.js';
import * as tabbar from './tabbar.js';
import * as newtab from './newtab.js';
import * as overflow from './overflow.js';
import * as find from './find.js';

function boot() {
    const ready = available();
    console.log('brochure: bridge ' + (ready ? 'ready' : 'unavailable'));
    document.documentElement.dataset.bridge = ready ? 'ready' : 'unavailable';
    tabs.init();
    initNavigation();
    tabbar.init();
    newtab.init();
    overflow.init();
    find.init();
    document.getElementById('tabs-button').addEventListener('click', tabbar.toggle);

    const count = document.getElementById('tab-count');
    const updateCount = () => {
        count.textContent = String(tabs.all().length || 1);
    };
    tabs.onChange(updateCount);
    updateCount();
}

if (document.readyState === 'loading')
    document.addEventListener('DOMContentLoaded', boot);
else
    boot();
