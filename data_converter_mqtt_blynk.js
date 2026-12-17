function initialize(context) {
}

function handleUplink(context) {
  const { device, topic, payload, headers } = context;

  if (topic !== 'data/amonia') {
    return;
  }

  // Tratamento de autenticação caso o cabeçalho exista
  if (headers && headers.authorization !== undefined) {
    const authorization = String(headers.authorization).trim();
    if (authorization.length === 0) {
      return;
    }
  }

  if (payload === undefined || payload === null) {
    return;
  }

  // Função auxiliar para extrair valores numéricos após o prefixo de cada linha
  function extractNumber(line, prefix) {
    if (line.indexOf(prefix) !== 0) {
      return null;
    }
    const valueText = line.slice(prefix.length).trim();
    let end = 0;
    while (end < valueText.length) {
      const ch = valueText.charAt(end);
      if ((ch >= '0' && ch <= '9') || ch === '.' || (ch === '-' && end === 0)) {
        end++;
      } else {
        break;
      }
    }
    if (end > 0) {
      const parsed = Number(valueText.slice(0, end));
      if (isFinite(parsed)) {
        return parsed;
      }
    }
    return null;
  }

  try {
    const plainText = new TextDecoder().decode(payload);

    let ammoniaValue = null;
    let riskStatus = null;
    let tempValue = null;
    let humValue = null;

    // Divide o texto limpo linha por linha para ler as variáveis
    const lines = plainText.split('\n');

    for (let i = 0; i < lines.length; i++) {
      const line = lines[i].trim();

      if (line.indexOf('Amônia NH3:') === 0) {
        ammoniaValue = extractNumber(line, 'Amônia NH3:');
      } else if (line.indexOf('Temperatura:') === 0) {
        tempValue = extractNumber(line, 'Temperatura:');
      } else if (line.indexOf('Umidade:') === 0) {
        humValue = extractNumber(line, 'Umidade:');
      } else if (line.indexOf('Status:') === 0) {
        const value = line.slice('Status:'.length).trim();
        if (value.length > 0) {
          riskStatus = value;
        }
      }
    }

    if (
      ammoniaValue === null &&
      riskStatus === null &&
      tempValue === null &&
      humValue === null
    ) {
      return;
    }

    // Aloca os valores nos Datastreams do painel
    if (ammoniaValue !== null) {
      device.setDataStreamValue('V0', ammoniaValue);
    }
    if (riskStatus !== null) {
      device.setDataStreamValue('V1', riskStatus);
    }
    if (tempValue !== null) {
      device.setDataStreamValue('Temperatura', tempValue);
    }
    if (humValue !== null) {
      device.setDataStreamValue('Umidade', humValue);
    }
  } catch (error) {
    // Ignora payloads malformados
    return;
  }
}