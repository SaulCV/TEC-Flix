import type { Page, Route } from '@playwright/test';

type Video = {
  id: string;
  titulo: string;
  autor: string;
  duracion: number;
  fecha_carga: string;
  tema: string;
  etiquetas: string[];
  estado_acceso: 'público' | 'privado';
  url_stream?: string;
};

const initialVideos: Video[] = [
  { id: 'video-01', titulo: 'Atajos de Git para proyectos', autor: 'demo', duracion: 510, fecha_carga: '2026-03-20T14:30:00Z', tema: 'Tecnología', etiquetas: ['git', 'programación'], estado_acceso: 'público', url_stream: 'https://streams.example.test/video-01/manifest.mpd' },
  { id: 'video-02', titulo: 'Cocina rápida para estudiantes', autor: 'María Solís', duracion: 420, fecha_carga: '2026-03-19T13:15:00Z', tema: 'Estilo de vida', etiquetas: ['cocina', 'estudiantes'], estado_acceso: 'público' },
  { id: 'video-03', titulo: 'Diseño de sistemas modernos', autor: 'Carlos Vega', duracion: 780, fecha_carga: '2026-03-18T16:00:00Z', tema: 'Tecnología', etiquetas: ['arquitectura', 'sistemas'], estado_acceso: 'público' },
  { id: 'video-04', titulo: 'Energía renovable en Costa Rica', autor: 'Luis Mora', duracion: 660, fecha_carga: '2026-03-17T11:45:00Z', tema: 'Ciencia', etiquetas: ['energía', 'ambiente'], estado_acceso: 'público' },
  { id: 'video-05', titulo: 'Fotografía con luz natural', autor: 'Sofía Jiménez', duracion: 540, fecha_carga: '2026-03-16T15:20:00Z', tema: 'Arte', etiquetas: ['fotografía', 'creatividad'], estado_acceso: 'público' },
  { id: 'video-06', titulo: 'Introducción a los algoritmos', autor: 'Ana Rojas', duracion: 900, fecha_carga: '2026-03-15T10:00:00Z', tema: 'Educación', etiquetas: ['algoritmos', 'programación'], estado_acceso: 'público' },
  { id: 'video-07', titulo: 'Jardines para espacios pequeños', autor: 'Daniela Castro', duracion: 480, fecha_carga: '2026-03-14T12:10:00Z', tema: 'Estilo de vida', etiquetas: ['jardinería', 'hogar'], estado_acceso: 'público' },
  { id: 'video-08', titulo: 'Música para concentrarse', autor: 'TEC-Flix', duracion: 1200, fecha_carga: '2026-03-13T17:35:00Z', tema: 'Música', etiquetas: ['música', 'estudio'], estado_acceso: 'público' },
  { id: 'video-09', titulo: 'Notas sobre estructura de datos', autor: 'demo', duracion: 720, fecha_carga: '2026-03-12T09:50:00Z', tema: 'Educación', etiquetas: ['árboles', 'estructuras'], estado_acceso: 'privado' },
  { id: 'video-10', titulo: 'Observación de aves en el campus', autor: 'Andrés Quesada', duracion: 600, fecha_carga: '2026-03-11T14:05:00Z', tema: 'Naturaleza', etiquetas: ['aves', 'campus'], estado_acceso: 'público' },
  { id: 'video-11', titulo: 'Paisajes de Costa Rica', autor: 'Luis Mora', duracion: 840, fecha_carga: '2026-03-10T08:30:00Z', tema: 'Documental', etiquetas: ['Costa Rica', 'paisajes'], estado_acceso: 'público' },
  { id: 'video-12', titulo: 'Química cotidiana en casa', autor: 'Elena Vargas', duracion: 570, fecha_carga: '2026-03-09T15:40:00Z', tema: 'Ciencia', etiquetas: ['química', 'experimentos'], estado_acceso: 'público' },
  { id: 'video-13', titulo: 'Recorrido por el laboratorio', autor: 'José Ramírez', duracion: 450, fecha_carga: '2026-03-08T11:25:00Z', tema: 'Comunidad', etiquetas: ['laboratorio', 'campus'], estado_acceso: 'público' },
  { id: 'video-14', titulo: 'Salud mental durante exámenes', autor: 'Valeria Soto', duracion: 690, fecha_carga: '2026-03-07T16:55:00Z', tema: 'Bienestar', etiquetas: ['bienestar', 'estudiantes'], estado_acceso: 'público' },
  { id: 'video-15', titulo: 'Técnicas de dibujo digital', autor: 'Pablo Méndez', duracion: 960, fecha_carga: '2026-03-06T10:15:00Z', tema: 'Arte', etiquetas: ['dibujo', 'diseño'], estado_acceso: 'público' },
  { id: 'video-16', titulo: 'Una tarde en el campus', autor: 'Sofía Jiménez', duracion: 510, fecha_carga: '2026-03-05T13:00:00Z', tema: 'Comunidad', etiquetas: ['campus', 'vida estudiantil'], estado_acceso: 'público' },
  { id: 'video-17', titulo: 'Bases de datos desde cero', autor: 'Kevin Araya', duracion: 1080, fecha_carga: '2026-03-04T09:35:00Z', tema: 'Tecnología', etiquetas: ['bases de datos', 'SQL'], estado_acceso: 'público' },
  { id: 'video-18', titulo: 'Voces de la comunidad TEC', autor: 'María Solís', duracion: 750, fecha_carga: '2026-03-03T17:10:00Z', tema: 'Comunidad', etiquetas: ['entrevistas', 'comunidad'], estado_acceso: 'público' },
  { id: 'video-19', titulo: 'Workshop de robótica', autor: 'Andrés Quesada', duracion: 870, fecha_carga: '2026-03-02T12:45:00Z', tema: 'Tecnología', etiquetas: ['robótica', 'electrónica'], estado_acceso: 'público' },
  { id: 'video-20', titulo: 'Yoga breve para estudiar', autor: 'Daniela Castro', duracion: 390, fecha_carga: '2026-03-01T08:05:00Z', tema: 'Bienestar', etiquetas: ['yoga', 'pausas activas'], estado_acceso: 'público' },
];

export async function mockApiRoutes(page: Page, username: string, password: string): Promise<void> {
  let videos = structuredClone(initialVideos);
  const accounts = new Map([[username, password]]);

  await page.route('**/login', async (route) => {
    if (await respondToPreflight(route)) return;
    await mockLogin(route, accounts);
  });
  await page.route('**/register', async (route) => {
    if (await respondToPreflight(route)) return;
    const credentials = route.request().postDataJSON() as { username?: string; password?: string };
    if (!credentials.username || !credentials.password) {
      await respondJson(route, { error: 'Invalid JSON or field types' }, 400);
    } else if (accounts.has(credentials.username)) {
      await respondJson(route, { error: 'Ya existe una cuenta con ese nombre de usuario.' }, 409);
    } else {
      accounts.set(credentials.username, credentials.password);
      await respondJson(route, { status: 'success', quota_bytes: 1000 }, 201);
    }
  });
  await page.route('**/users/*/quota', async (route) => {
    if (await respondToPreflight(route)) return;
    await respondJson(route, {
      username,
      max_quota_bytes: 1073741824,
      used_bytes: 268435456,
      available_bytes: 805306368,
    });
  });
  await page.route('**/videos**', async (route) => {
    if (await respondToPreflight(route)) return;
    const request = route.request();
    const url = new URL(request.url());
    const videoId = decodeURIComponent(url.pathname.split('/').pop() ?? '');

    if (request.method() === 'GET') {
      const owner = url.searchParams.get('user') ?? '';
      const pageNumber = Number(url.searchParams.get('page') ?? 1);
      const limit = Number(url.searchParams.get('limit') ?? 10);
      const sortBy = url.searchParams.get('sortBy') ?? 'fecha_carga';
      const order = url.searchParams.get('order') ?? 'desc';
      const visibleVideos = videos.filter((video) => video.estado_acceso === 'público' || video.autor === owner);
      const direction = order === 'asc' ? 1 : -1;
      visibleVideos.sort((left, right) => {
        const comparison = sortBy === 'fecha_carga'
          ? Date.parse(left.fecha_carga) - Date.parse(right.fecha_carga)
          : left[sortBy as 'titulo' | 'autor'].localeCompare(right[sortBy as 'titulo' | 'autor'], 'es');
        return comparison * direction;
      });
      const offset = (pageNumber - 1) * limit;
      await respondJson(route, {
          page: pageNumber,
          limit,
          total: visibleVideos.length,
          total_pages: Math.ceil(visibleVideos.length / limit),
          videos: visibleVideos.slice(offset, offset + limit),
      });
      return;
    }

    if (request.method() === 'PATCH') {
      const video = videos.find((entry) => entry.id === videoId);
      if (!video) {
        await respondJson(route, { error: 'Video no encontrado.' }, 404);
        return;
      }
      Object.assign(video, request.postDataJSON());
      await respondJson(route, { status: 'success', message: 'Metadata updated' });
      return;
    }

    if (request.method() === 'DELETE') {
      videos = videos.filter((video) => video.id !== videoId);
      await respondJson(route, { status: 'success', message: 'Metadata deleted' });
      return;
    }

    await respondJson(route, { error: 'Método no permitido.' }, 405);
  });
}

async function mockLogin(route: Route, accounts: Map<string, string>): Promise<void> {
  const credentials = route.request().postDataJSON() as { username?: string; password?: string };
  if (credentials.username && accounts.get(credentials.username) === credentials.password) {
    await respondJson(route, { status: 'success', username: credentials.username, token: 'test-token' });
    return;
  }
  await respondJson(route, { error: 'El nombre de usuario o la contraseña no son correctos.' }, 401);
}

async function respondToPreflight(route: Route): Promise<boolean> {
  if (route.request().method() !== 'OPTIONS') return false;
  await route.fulfill({
    status: 204,
    headers: {
      'Access-Control-Allow-Origin': '*',
      'Access-Control-Allow-Methods': 'GET, POST, PATCH, DELETE, OPTIONS',
      'Access-Control-Allow-Headers': 'content-type',
    },
  });
  return true;
}

async function respondJson(route: Route, json: unknown, status = 200): Promise<void> {
  await route.fulfill({
    status,
    headers: { 'Access-Control-Allow-Origin': '*' },
    json,
  });
}
