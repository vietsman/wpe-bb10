// Screen stack. Screens are lazy-loaded ES modules registered by name.

const screens = new Map();
let container;
const stack = [];

export function register(name, factory) {
    screens.set(name, factory);
}

export function has(name) {
    return screens.has(name);
}

export async function open(name) {
    const factory = screens.get(name);
    if (!factory)
        return null;
    const element = await factory();
    if (!container)
        container = document.getElementById('content');
    element.classList.add('screen');
    element.dataset.screen = name;
    container.append(element);
    stack.push(element);
    document.documentElement.dataset.screen = name;
    return element;
}

export function close() {
    const element = stack.pop();
    if (element)
        element.remove();
    document.documentElement.dataset.screen = stack.length
        ? stack[stack.length - 1].dataset.screen
        : 'none';
}
