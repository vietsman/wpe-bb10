// Transient toast messages.

let element;
let timer;

export function show(text, duration = 2000) {
    if (!element)
        element = document.getElementById('toast');
    if (!element)
        return;
    element.textContent = text;
    element.hidden = false;
    element.classList.add('visible');
    if (timer)
        clearTimeout(timer);
    timer = setTimeout(() => {
        element.classList.remove('visible');
        element.hidden = true;
    }, duration);
}
