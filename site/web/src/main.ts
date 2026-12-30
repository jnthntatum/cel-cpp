import './playground/styles.css';
import { mountPlayground } from './playground/app';

const root = document.getElementById('app');
if (!root) {
  throw new Error('Missing #app root element');
}

mountPlayground(root);
