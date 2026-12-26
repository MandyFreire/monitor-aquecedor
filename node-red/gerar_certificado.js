// Gera o certificado do servidor OPC UA e uma cópia do fluxo com os caminhos deste PC.
// Uso: node gerar_certificado.js "<pasta .node-red>"
// Requer o nó node-red-contrib-opcua-server-refresh já instalado nessa pasta.
const path = require('path'), fs = require('fs'), os = require('os');

const pasta = path.resolve(process.argv[2] || path.join(os.homedir(), '.node-red'));
const opcua = require('module').createRequire(path.join(pasta, 'x.js'))('node-opcua');

(async () => {
  const saida = path.join(pasta, 'opcua_cert');
  const cert = path.join(saida, 'cert.pem');
  const cm = new opcua.OPCUACertificateManager({ rootFolder: path.join(saida, 'pki') });
  await cm.initialize();
  if (!fs.existsSync(cert)) {
    await cm.createSelfSignedCertificate({
      applicationUri: 'urn:' + os.hostname() + ':NodeOPCUA-Server-54845',
      subject: '/CN=Monitor do Aquecedor',
      dns: [os.hostname()], ip: [],
      startDate: new Date(), validity: 3650, outputFile: cert
    });
  }
  const fluxo = JSON.parse(fs.readFileSync(path.join(__dirname, 'fluxo_aquecedor.json'), 'utf8'));
  const no = fluxo.find(n => n.type === 'opcua-compact-server-refresh');
  no.publicCertificateFile = cert;
  no.privateCertificateFile = cm.privateKey;
  const destino = path.join(__dirname, 'fluxo_local.json');
  fs.writeFileSync(destino, JSON.stringify(fluxo, null, 2) + '\n');
  console.log('Certificado:', cert);
  console.log('Importe no Node-RED:', destino);
  process.exit(0);
})().catch(e => { console.error('ERRO', e); process.exit(1); });
