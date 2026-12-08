// Vstup pro všechny stránky (layout): formuláře s data-confirm (R34).
import { wireConfirmForms } from './ui/confirmSubmit';

wireConfirmForms(document.querySelectorAll<HTMLFormElement>('form[data-confirm]'), (message) => window.confirm(message));
