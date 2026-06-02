// Тестовые данные. Позже заменим на запрос к прошивке: fetch('/api/sensors').
const sensors = [
  { name: 'Улица',    temp: '+18.4 °C', hum: '62 %', ch: 1 },
  { name: 'Гостиная', temp: '+23.1 °C', hum: '45 %', ch: 1 },
  { name: 'Подвал',   temp: '+12.7 °C', hum: '71 %', ch: 1 },
];

function renderSensors() {
  const tbody = document.querySelector('#sensors tbody');
  tbody.innerHTML = '';
  for (const s of sensors) {
    const tr = document.createElement('tr');
    tr.innerHTML =
      `<td>${s.name}</td><td>${s.temp}</td><td>${s.hum}</td><td>${s.ch}</td>`;
    tbody.appendChild(tr);
  }
}

// ---- Управление миганием через REST API ----
const toggle = document.querySelector('#blink-toggle');

// Считываем текущее состояние мигания с прошивки и ставим переключатель.
async function loadBlink() {
  try {
    const r = await fetch('/api/blink');
    const j = await r.json();
    toggle.checked = j.enabled;
  } catch (e) {
    console.error('Не удалось получить состояние мигания', e);
  }
}

// При переключении — отправляем новое состояние на прошивку.
toggle.addEventListener('change', async () => {
  try {
    const r = await fetch('/api/blink', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ enabled: toggle.checked }),
    });
    const j = await r.json();
    toggle.checked = j.enabled;  // синхронизируемся с тем, что реально применилось
  } catch (e) {
    console.error('Не удалось переключить мигание', e);
  }
});

// ---- Текущие дата/время с устройства (часы DS3231) ----
async function loadTime() {
  try {
    const r = await fetch('/api/time');
    const j = await r.json();
    document.querySelector('#status').textContent = j.datetime
      ? `${j.datetime}` + (j.temp != null ? `  ·  ${j.temp.toFixed(1)} °C` : '')
      : 'часы недоступны';
  } catch (e) {
    document.querySelector('#status').textContent = 'нет связи с устройством';
  }
}

renderSensors();
loadBlink();
loadTime();
setInterval(loadTime, 1000);  // обновляем время раз в секунду
