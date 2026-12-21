// URL field and navigation controls.

import { post } from './bridge.js';

export function initNavigation() {
    const input = document.getElementById('url');
    const go = document.getElementById('go');
    if (!input || !go)
        return;

    const submit = () => {
        const value = input.value.trim();
        if (!value)
            return;
        try {
            post('loadURL', value);
        } catch (error) {
            console.error('brochure: submit failed: ' + error);
        }
        input.blur();
    };

    go.addEventListener('click', submit);
    input.addEventListener('keydown', (event) => {
        if (event.key === 'Enter') {
            event.preventDefault();
            submit();
        }
    });
}
