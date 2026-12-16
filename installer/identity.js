const utf8 = new TextEncoder();
const b64 = bytes => btoa(String.fromCharCode(...new Uint8Array(bytes)));
const sha = data => crypto.subtle.digest('SHA-256', typeof data === 'string' ? utf8.encode(data) : data);

export async function proof(text, secret) {
  const work = new Uint8Array(secret);
  for (const byte of utf8.encode(text)) {
    const index = byte % 32, shift = work[(index + 1) % 32] & 7, value = byte ^ work[index];
    work[index] = ((value << shift) | (value >>> (8 - shift))) & 255;
  }
  return b64(await sha(work));
}

// One random identity per new device; firmware persists it before registration.
export async function newInstallation() {
  const id = crypto.randomUUID();
  const keys = await crypto.subtle.generateKey({name: 'ECDSA', namedCurve: 'P-256'}, true, ['sign', 'verify']);
  const pub = await crypto.subtle.exportKey('spki', keys.publicKey);
  const priv = await crypto.subtle.exportKey('pkcs8', keys.privateKey);
  const secret = await sha(`${id}.${b64(pub)}.${b64(await sha(id))}`);
  return JSON.stringify({installation_id: id, public_key: b64(pub), private_key: b64(priv), secret: b64(secret),
    registration_proof: await proof(`${id}.${b64(await sha(pub))}`, secret)});
}
