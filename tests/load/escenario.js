// Prueba de carga de Tecflix con k6.
// Cada usuario virtual simula a una persona: inicia sesión, abre el catálogo
// y consulta su perfil. Todo pasa por Nginx, igual que la web.
//
// Variables:
//   VUS       usuarios concurrentes (por defecto 50)
//   DURACION  duración de la prueba (por defecto 60s)
//   HOST      dónde está Nginx (por defecto host.docker.internal)
import http from 'k6/http';
import { check, sleep } from 'k6';

const HOST = __ENV.HOST || 'host.docker.internal';
const USERS = `http://${HOST}:18080`;
const METADATA = `http://${HOST}:18081`;
const CUENTAS = 20;
const PASSWORD = 'Clave123!';
const JSON_HEADERS = { headers: { 'Content-Type': 'application/json' }, timeout: '5s' };

export const options = {
  vus: Number(__ENV.VUS || 50),
  duration: __ENV.DURACION || '60s',
  summaryTrendStats: ['avg', 'p(50)', 'p(95)', 'p(99)', 'max'],
};

// Crea las cuentas de prueba una sola vez. Si ya existen, el 409 no importa.
export function setup() {
  for (let i = 1; i <= CUENTAS; i++) {
    http.post(`${USERS}/register`,
      JSON.stringify({ username: `carga${i}`, password: PASSWORD }),
      Object.assign({ responseCallback: http.expectedStatuses(200, 201, 409) }, JSON_HEADERS));
  }
}

export default function () {
  const usuario = `carga${(__VU % CUENTAS) + 1}`;

  const login = http.post(`${USERS}/login`,
    JSON.stringify({ username: usuario, password: PASSWORD }),
    Object.assign({ tags: { paso: 'login' } }, JSON_HEADERS));
  check(login, { 'login 200': (r) => r.status === 200 });

  const catalogo = http.get(`${METADATA}/videos`, { tags: { paso: 'catalogo' }, timeout: '5s' });
  check(catalogo, { 'catalogo 200': (r) => r.status === 200 });

  const perfil = http.get(`${USERS}/users/${usuario}`, { tags: { paso: 'perfil' }, timeout: '5s' });
  check(perfil, { 'perfil 200': (r) => r.status === 200 });

  sleep(1); // tiempo que una persona tarda entre clics
}
