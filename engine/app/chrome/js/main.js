// Chrome entry point.

import { available } from './bridge.js';
import { initNavigation } from './navigation.js';

function boot() {
    const ready = available();
    console.log('brochure: bridge ' + (ready ? 'ready' : 'unavailable'));
    document.documentElement.dataset.bridge = ready ? 'ready' : 'unavailable';
    initNavigation();
}

if (document.readyState === 'loading')
    document.addEventListener('DOMContentLoaded', boot);
else
    boot();
