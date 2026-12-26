// node gerar_logo.js - logo.png (o logotipo aprovado em telas-proposta.html, transparente, 2x) e icone.png (a roda em chamas).
const { chromium } = require('playwright'), path = require('path'), url = f => 'file://' + path.join(__dirname, f);
(async () => {
  const b = await chromium.launch();
  const p = await b.newPage({ viewport: { width: 1920, height: 1080 }, deviceScaleFactor: 2 });
  await p.goto(url('telas-proposta.html'));
  await p.waitForFunction(() => document.title == 'ok');
  await p.evaluate(() => { // so o logotipo, sem o resto da tela
    document.getElementById('bg').remove(); document.body.style.background = 'transparent';
    for (const e of [...document.getElementById('s').children]) if (e.tagName != 'defs' && !(e.tagName == 'g' && e.textContent.includes('ZARATHOS'))) e.remove();
  });
  await p.screenshot({ path: path.join(__dirname, 'logo.png'), omitBackground: true, clip: { x: 1090, y: 24, width: 800, height: 270 } });
  const i = await b.newPage({ viewport: { width: 256, height: 256 } });
  await i.goto(url('telas-proposta.html'));
  await i.setContent('<body style="margin:0;background:transparent"><canvas id=c width=256 height=256></canvas>');
  const data = f => 'data:image/png;base64,' + require('fs').readFileSync(path.join(__dirname, f)).toString('base64');
  await i.evaluate(async ([wheel, flame]) => {
    const load = s => new Promise(r => { const m = new Image(); m.onload = () => r(m); m.src = s; });
    const [w, f] = [await load(wheel), await load(flame)], x = document.getElementById('c').getContext('2d'), k = 1.62;
    const fire = a => { x.globalCompositeOperation = 'lighter'; x.globalAlpha = a; x.drawImage(f, 0, 0, 160, 192, 128 - 80 * k, 164 - 128 * k, 160 * k, 192 * k); x.globalCompositeOperation = 'source-over'; x.globalAlpha = 1; };
    x.fillStyle = '#100602'; x.beginPath(); x.roundRect(0, 0, 256, 256, 40); x.fill(); x.save(); x.clip();
    fire(1); x.drawImage(w, 128 - 52 * k, 164 - 52 * k, 104 * k, 104 * k); fire(.7); x.restore();
  }, [data('roda.png'), data('roda_fogo.png')]);
  await i.screenshot({ path: path.join(__dirname, 'icone.png'), omitBackground: true });
  await b.close();
})();
