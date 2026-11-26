import { hashPasswordScrypt } from '../src/security/crypto.js';

const pwd = process.argv[2];
if (!pwd || pwd.length < 8) {
  console.error('Usage: node scripts/hash-password.js "<your-strong-password-min-8-chars>"');
  process.exit(1);
}

console.log(hashPasswordScrypt(pwd));
