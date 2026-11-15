export type AuthResult =
  | { success: true; user: MockUser }
  | { success: false; message: string };

export type MockUser = {
  email: string;
  name: string;
  password: string;
};

const demoUser: MockUser = {
  email: 'demo@tecflix.com',
  name: 'Usuario demo',
  password: 'TecFlix123!',
};

const users: MockUser[] = [demoUser];

export const demoCredentials = {
  email: demoUser.email,
  password: demoUser.password,
};

export function mockLogin(email: string, password: string): AuthResult {
  const user = users.find(
    (candidate) =>
      candidate.email.toLowerCase() === email.trim().toLowerCase() &&
      candidate.password === password,
  );

  return user
    ? { success: true, user }
    : { success: false, message: 'El correo o la contraseña no son correctos.' };
}

export function mockRegister(
  name: string,
  email: string,
  password: string,
): AuthResult {
  const normalizedEmail = email.trim().toLowerCase();

  if (users.some((user) => user.email.toLowerCase() === normalizedEmail)) {
    return { success: false, message: 'Ya existe una cuenta con ese correo.' };
  }

  const user = { name: name.trim(), email: normalizedEmail, password };
  users.push(user);
  return { success: true, user };
}
