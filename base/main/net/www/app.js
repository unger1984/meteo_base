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
loadTime();
setInterval(loadTime, 1000);  // обновляем время раз в секунду
