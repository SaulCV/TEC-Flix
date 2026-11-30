import { cleanup, fireEvent, render, screen, waitFor } from '@testing-library/react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import App from './App';
import * as api from './api';

vi.mock('./Catalog', () => ({
  default: ({ user, onLogout }: { user: { username: string }; onLogout: () => void }) => (
    <div>
      <span>Catálogo de {user.username}</span>
      <button type="button" onClick={onLogout}>
        Salir
      </button>
    </div>
  ),
}));

describe('App', () => {
  beforeEach(() => {
    window.sessionStorage.clear();
    vi.restoreAllMocks();
  });

  afterEach(() => {
    cleanup();
  });

  it('inicia sesión, guarda la sesión y permite cerrar sesión', async () => {
    vi.spyOn(api, 'login').mockResolvedValueOnce({ username: 'kevin', token: 'tok-1' });

    render(<App />);

    fireEvent.change(screen.getByLabelText('Nombre de usuario'), { target: { value: '  kevin  ' } });
    fireEvent.change(screen.getByLabelText('Contraseña'), { target: { value: 'Kevin2026!' } });
    fireEvent.click(screen.getByRole('button', { name: 'Iniciar sesión' }));

    await waitFor(() => {
      expect(screen.getByText('Catálogo de kevin')).toBeTruthy();
    });
    expect(api.login).toHaveBeenCalledWith('kevin', 'Kevin2026!');
    expect(window.sessionStorage.getItem('tecflix-session')).toContain('tok-1');

    fireEvent.click(screen.getByRole('button', { name: 'Salir' }));
    expect(screen.getByRole('heading', { name: 'Bienvenido a TEC-Flix' })).toBeTruthy();
    expect(window.sessionStorage.getItem('tecflix-session')).toBeNull();
  });

  it('muestra error en login fallido y permite cambiar a registro', async () => {
    vi.spyOn(api, 'login').mockRejectedValueOnce(new Error('Usuario o clave incorrectos'));
    vi.spyOn(api, 'register').mockResolvedValueOnce({ username: 'saul', token: 'tok-2' });

    render(<App />);

    fireEvent.change(screen.getByLabelText('Nombre de usuario'), { target: { value: 'kevin' } });
    fireEvent.change(screen.getByLabelText('Contraseña'), { target: { value: 'wrong' } });
    fireEvent.click(screen.getByRole('button', { name: 'Iniciar sesión' }));

    await waitFor(() => {
      expect(screen.getByRole('alert').textContent).toBe('Usuario o clave incorrectos');
    });

    fireEvent.click(screen.getByRole('button', { name: 'Regístrate' }));
    expect(screen.getByRole('heading', { name: 'Crea tu cuenta' })).toBeTruthy();

    fireEvent.change(screen.getByLabelText('Nombre de usuario'), { target: { value: 'saul' } });
    fireEvent.change(screen.getByLabelText('Contraseña'), { target: { value: 'Saul2026!' } });
    fireEvent.click(screen.getByRole('button', { name: 'Crear cuenta' }));

    await waitFor(() => {
      expect(screen.getByText('Catálogo de saul')).toBeTruthy();
    });
  });

  it('restaura sesiones válidas y limpia sesiones corruptas en sessionStorage', () => {
    window.sessionStorage.setItem('tecflix-session', '{json-roto');
    const { unmount } = render(<App />);
    expect(screen.getByRole('heading', { name: 'Bienvenido a TEC-Flix' })).toBeTruthy();
    expect(window.sessionStorage.getItem('tecflix-session')).toBeNull();
    unmount();

    window.sessionStorage.setItem('tecflix-session', JSON.stringify({ username: 'kevin', token: 'valid' }));
    render(<App />);
    expect(screen.getByText('Catálogo de kevin')).toBeTruthy();
  });
});