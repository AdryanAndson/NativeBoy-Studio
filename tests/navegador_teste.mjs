// Opens the browser version of the test ROM (botoes_test.gb) in a headless Chromium: waits for the game,
// starts it, holds the A key and checks the picture changes; screenshots + results as annotations.
// usage: node navegador_teste.mjs <url> <screenshots folder>
import { chromium } from 'playwright';
import fs from 'fs';
var logs = [];
const [url, out] = process.argv.slice(2);
const crash = (e) => { console.log(`::error title=Teste quebrou::${String(e && e.stack || e).replace(/\n/g, ' ').slice(0, 900)}`);
  try { console.log(`::error title=Console até aqui::${logs.join(' | ').slice(-900)}`); } catch {} process.exit(1); };
process.on('uncaughtException', crash);
process.on('unhandledRejection', crash);
const notice = (t, m) => console.log(`::notice title=${t}::${m.replace(/\n/g, ' ')}`);
const fail = (t, m) => { console.log(`::error title=${t}::${m.replace(/\n/g, ' ')}`); process.exitCode = 1; };
const browser = await chromium.launch({ args: ['--use-gl=swiftshader', '--enable-unsafe-swiftshader', '--autoplay-policy=no-user-gesture-required'] });
const page = await browser.newPage({ viewport: { width: 1024, height: 640 } });
page.on('console', m => logs.push(`${m.type()}: ${m.text()}`));
page.on('pageerror', e => { logs.push(`ERRO: ${e.message}`); console.log(`::error title=Erro no jogo (pilha)::${String(e.stack || e.message).replace(/\n/g, ' <- ').slice(0, 1800)}`); });
const shot = async (name) => {
  const buf = await page.screenshot({ path: `${out}/${name}.png`, timeout: 90000 });
  // small preview in the log, in pieces (the log cuts long lines)
  const small = await page.screenshot({ timeout: 90000, type: 'jpeg', quality: 55, scale: 'css', clip: { x: 0, y: 0, width: 1024, height: 640 } });
  const b64 = small.toString('base64');
  for (let i = 0; i * 12000 < b64.length; i++) console.log(`PREVIA ${name} ${i} ${b64.substr(i * 12000, 12000)}`);
  return buf;
};
const t0 = Date.now();
await page.goto(url);
await shot('1_carregando');
// the page removes its "loading" screen at the game's first picture
let started = false;
for (let i = 0; i < 120 && !started; i++) { started = await page.evaluate(() => !document.getElementById('carga') || document.getElementById('carga').style.opacity === '0'); if (!started) await page.waitForTimeout(500); }
if (!started) fail('Navegador', 'o jogo não começou em 60 s');
else notice('Navegador', `o jogo começou em ${((Date.now() - t0) / 1000).toFixed(1)} s`);
await page.waitForTimeout(4000);                       // (power-on animation and the title screen)
await shot('2_tela_inicial');
await page.keyboard.press('Enter');                    // "Novo jogo"
await page.waitForTimeout(2500);
const a = await shot('3_jogando');
await page.keyboard.down('x');                         // A held: its box fills
await page.waitForTimeout(900);
const b = await shot('4_apertando_A');
await page.keyboard.up('x');
await page.keyboard.press('Escape');                   // the menu
await page.waitForTimeout(1200);
await shot('5_menu');
const diff = Buffer.compare(a, b) !== 0;
if (!diff) fail('Navegador', 'a tecla A não mudou a imagem'); else notice('Navegador', 'tecla A respondeu (a imagem mudou)');
const errs = logs.filter(l => /ERRO|error|abort|RuntimeError|Aborted/i.test(l));
fs.writeFileSync(`${out}/console.txt`, logs.join('\n'));
// the console, a few lines per annotation (what the game printed, errors with their stack)
const all = logs.join('\n');
for (let i = 0, k = 0; i < all.length && k < 8; i += 900, k++) notice(`Console do navegador ${k + 1}`, all.slice(i, i + 900));
if (errs.some(l => /abort|RuntimeError|Aborted|unreachable/i.test(l))) fail('Navegador', 'erro grave no console: ' + errs[0].slice(0, 300));
await browser.close();
console.log(process.exitCode ? 'TESTE NAVEGADOR FALHOU' : 'TESTE NAVEGADOR OK');
