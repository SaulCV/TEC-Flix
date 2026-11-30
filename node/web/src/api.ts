const USERS_API_URL = (import.meta.env.VITE_USERS_API_URL ?? 'http://localhost:18080').replace(/\/+$/, '');
const METADATA_API_URL = (import.meta.env.VITE_METADATA_API_URL ?? 'http://localhost:18081').replace(/\/+$/, '');
const STREAMING_API_URL = (import.meta.env.VITE_STREAMING_API_URL ?? 'http://localhost:18082').replace(/\/+$/, '');

export type AuthenticatedUser = {
  username: string;
  token: string;
};

export type StorageQuota = {
  username: string;
  max_quota_bytes: number;
  used_bytes: number;
  available_bytes: number;
};

export type VideoMetadata = {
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

export type VideosPage = {
  page: number;
  limit: number;
  total: number;
  total_pages: number;
  videos: VideoMetadata[];
};

export type NewVideoMetadata = Pick<
  VideoMetadata,
  'titulo' | 'autor' | 'duracion' | 'tema' | 'etiquetas' | 'estado_acceso' | 'url_stream'
>;

type JsonRecord = Record<string, unknown>;

async function requestJson<T>(url: string, init?: RequestInit): Promise<T> {
  const response = await fetch(url, init);
  const responseText = await response.text();
  let payload: unknown;

  try {
    payload = JSON.parse(responseText);
  } catch {
    if (!response.ok) {
      throw new Error(responseText.trim() || `La API respondió con el estado ${response.status}.`);
    }
    throw new Error('La API devolvió una respuesta JSON inválida.');
  }

  if (!response.ok) {
    const message = isJsonRecord(payload) && typeof payload.error === 'string'
      ? payload.error
      : `La API respondió con el estado ${response.status}.`;
    throw new Error(message);
  }

  if (!isJsonRecord(payload)) {
    throw new Error('La API devolvió una respuesta JSON inválida.');
  }

  return payload as T;
}

function isJsonRecord(value: unknown): value is JsonRecord {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function jsonRequest(method: string, body: unknown): RequestInit {
  return {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  };
}

export async function login(username: string, password: string): Promise<AuthenticatedUser> {
  const result = await requestJson<unknown>(
    `${USERS_API_URL}/login`,
    jsonRequest('POST', { username, password }),
  );
  if (!isJsonRecord(result) || typeof result.username !== 'string' || typeof result.token !== 'string') {
    throw new Error('La API de usuarios devolvió una respuesta de login inválida.');
  }
  return { username: result.username, token: result.token };
}

export async function register(username: string, password: string): Promise<AuthenticatedUser> {
  await requestJson<JsonRecord>(
    `${USERS_API_URL}/register`,
    jsonRequest('POST', { username, password }),
  );
  return login(username, password);
}

export async function getStorageQuota(username: string, signal?: AbortSignal): Promise<StorageQuota> {
  const result = await requestJson<unknown>(
    `${USERS_API_URL}/users/${encodeURIComponent(username)}/quota`,
    { signal },
  );
  if (
    !isJsonRecord(result)
    || typeof result.username !== 'string'
    || result.username !== username
    || !isNonNegativeSafeInteger(result.max_quota_bytes)
    || result.max_quota_bytes === 0
    || !isNonNegativeSafeInteger(result.used_bytes)
    || !isNonNegativeSafeInteger(result.available_bytes)
  ) {
    throw new Error('La API de usuarios devolvió una respuesta de cuota inválida.');
  }
  return {
    username: result.username,
    max_quota_bytes: result.max_quota_bytes,
    used_bytes: result.used_bytes,
    available_bytes: result.available_bytes,
  };
}

export async function getVideos(
  username: string,
  page: number,
  limit: number,
  sortBy: 'titulo' | 'autor' | 'fecha_carga',
  order: 'asc' | 'desc',
  signal?: AbortSignal,
): Promise<VideosPage> {
  const params = new URLSearchParams({
    user: username,
    page: String(page),
    limit: String(limit),
    sortBy,
    order,
  });
  const result = await requestJson<unknown>(`${METADATA_API_URL}/videos?${params}`, { signal });
  if (
    !isJsonRecord(result)
    || typeof result.page !== 'number'
    || typeof result.limit !== 'number'
    || typeof result.total !== 'number'
    || typeof result.total_pages !== 'number'
    || !Array.isArray(result.videos)
    || !result.videos.every(isVideoMetadata)
  ) {
    throw new Error('La API de metadata devolvió una respuesta de catálogo inválida.');
  }
  return result as VideosPage;
}

export async function uploadVideo(userId: string, file: File): Promise<{ videoId: string }> {
  const formData = new FormData();
  formData.append('file', file, file.name);

  const result = await requestJson<unknown>(
    `${STREAMING_API_URL}/users/${encodeURIComponent(userId)}/videos`,
    { method: 'POST', body: formData },
  );
  if (!isJsonRecord(result) || typeof result.video_id !== 'string' || !result.video_id) {
    throw new Error('La API de streaming devolvió una respuesta de carga inválida.');
  }
  return { videoId: result.video_id };
}

export async function createVideoMetadata(video: NewVideoMetadata): Promise<void> {
  const result = await requestJson<unknown>(
    `${METADATA_API_URL}/videos`,
    jsonRequest('POST', video),
  );
  if (!isJsonRecord(result) || result.status !== 'success' || typeof result.id !== 'string') {
    throw new Error('La API de metadata devolvió una respuesta de creación inválida.');
  }
}

export function getDashManifestUrl(userId: string, videoId: string): string {
  return `${STREAMING_API_URL}/users/${encodeURIComponent(userId)}/videos/${encodeURIComponent(videoId)}/dash/manifest.mpd`;
}

function isVideoMetadata(value: unknown): value is VideoMetadata {
  return isJsonRecord(value)
    && typeof value.id === 'string'
    && typeof value.titulo === 'string'
    && typeof value.autor === 'string'
    && typeof value.duracion === 'number'
    && typeof value.fecha_carga === 'string'
    && typeof value.tema === 'string'
    && Array.isArray(value.etiquetas)
    && value.etiquetas.every((tag) => typeof tag === 'string')
    && (value.estado_acceso === 'público' || value.estado_acceso === 'privado');
}

function isNonNegativeSafeInteger(value: unknown): value is number {
  return typeof value === 'number' && Number.isSafeInteger(value) && value >= 0;
}

export async function updateVideoMetadata(
  video: Pick<VideoMetadata, 'id' | 'titulo' | 'tema' | 'estado_acceso' | 'etiquetas'>,
): Promise<void> {
  await requestJson<JsonRecord>(
    `${METADATA_API_URL}/videos/${encodeURIComponent(video.id)}`,
    jsonRequest('PATCH', {
      titulo: video.titulo,
      tema: video.tema,
      estado_acceso: video.estado_acceso,
      etiquetas: video.etiquetas,
    }),
  );
}

export async function deleteVideoMetadata(videoId: string): Promise<void> {
  await requestJson<JsonRecord>(
    `${METADATA_API_URL}/videos/${encodeURIComponent(videoId)}`,
    { method: 'DELETE' },
  );
}

export function extractVideoIdFromStreamUrl(urlStream?: string): string | null {
  if (!urlStream) return null;
  const match = urlStream.match(/\/users\/[^/]+\/videos\/([^/]+)\/dash\/manifest\.mpd$/);
  return match ? decodeURIComponent(match[1]) : null;
}

export async function deleteVideoStream(userId: string, videoId: string): Promise<void> {
  await requestJson<JsonRecord>(
    `${STREAMING_API_URL}/users/${encodeURIComponent(userId)}/videos/${encodeURIComponent(videoId)}`,
    { method: 'DELETE' },
  );
}