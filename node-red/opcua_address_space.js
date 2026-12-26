function constructAlarmAddressSpace(server, addressSpace, opcua, eventObjects, done) {
  // Servidor OPC UA do Monitor do Aquecedor.
  // Os valores vêm do contexto do fluxo (flow), preenchido pelos nós MQTT desta mesma aba.
  // Variáveis da pasta Configuracao são graváveis: o que um cliente OPC UA escrever
  // vira comando MQTT em casa/aquecedor/cmd/<parametro>.

  const namespace = addressSpace.getOwnNamespace();
  const Variant = opcua.Variant;
  const DataType = opcua.DataType;
  const ctx = node.context().flow;

  const root = addressSpace.findNode("RootFolder");
  const dev = namespace.addFolder(root.objects, { browseName: "Aquecedor" });
  const fMed = namespace.addFolder(dev, { browseName: "Medicoes" });
  const fSes = namespace.addFolder(dev, { browseName: "UltimaSessao" });
  const fAla = namespace.addFolder(dev, { browseName: "Alarmes" });
  const fCfg = namespace.addFolder(dev, { browseName: "Configuracao" });

  function lerDouble(chave) {
    const v = ctx.get(chave);
    return (v === undefined || v === null || isNaN(Number(v))) ? NaN : Number(v);
  }
  function lerBool(chave) { return ctx.get(chave) === true; }

  function varDouble(pasta, nome, chave, gravavel) {
    const def = {
      organizedBy: pasta,
      browseName: nome,
      nodeId: "ns=1;s=Aquecedor." + nome,
      dataType: "Double",
      minimumSamplingInterval: 1000,
      accessLevel: "CurrentRead",
      userAccessLevel: "CurrentRead",
      value: {
        get: function () {
          return new Variant({ dataType: DataType.Double, value: lerDouble(chave) });
        }
      }
    };
    if (gravavel) {
      def.accessLevel = "CurrentRead | CurrentWrite";
      def.userAccessLevel = "CurrentRead | CurrentWrite";
      def.value.set = function (variant) {
        const v = parseFloat(variant.value);
        if (isNaN(v)) return opcua.StatusCodes.BadTypeMismatch;
        ctx.set(chave, v);
        const pend = ctx.get("cmd_pend") || {};
        pend[nome] = v;
        ctx.set("cmd_pend", pend);
        return opcua.StatusCodes.Good;
      };
    }
    return namespace.addVariable(def);
  }

  function varBool(pasta, nome, chave) {
    return namespace.addVariable({
      organizedBy: pasta,
      browseName: nome,
      nodeId: "ns=1;s=Aquecedor." + nome,
      dataType: "Boolean",
      minimumSamplingInterval: 1000,
      accessLevel: "CurrentRead",
      userAccessLevel: "CurrentRead",
      value: {
        get: function () {
          return new Variant({ dataType: DataType.Boolean, value: lerBool(chave) });
        }
      }
    });
  }

  function varString(pasta, nome, chave) {
    return namespace.addVariable({
      organizedBy: pasta,
      browseName: nome,
      nodeId: "ns=1;s=Aquecedor." + nome,
      dataType: "String",
      minimumSamplingInterval: 1000,
      accessLevel: "CurrentRead",
      userAccessLevel: "CurrentRead",
      value: {
        get: function () {
          const v = ctx.get(chave);
          return new Variant({ dataType: DataType.String, value: v === undefined || v === null ? "" : String(v) });
        }
      }
    });
  }

  // Medições (telemetria)
  varBool(fMed, "Online", "online");
  varDouble(fMed, "T_Entrada", "tel_t_entrada");
  varDouble(fMed, "T_Saida", "tel_t_saida");
  varDouble(fMed, "Delta_T", "tel_delta_t");
  varDouble(fMed, "Vibracao_mg", "tel_vib_rms_mg");
  varBool(fMed, "Pressurizador", "tel_pressurizador");
  varBool(fMed, "Aceso", "tel_aceso");
  varDouble(fMed, "Sessao_s", "tel_sessao_s");
  varDouble(fMed, "Pilha_V", "tel_pilha_v");
  varDouble(fMed, "Pilha_Min_Ignicao_V", "tel_pilha_min_ignicao");
  varDouble(fMed, "Partidas_Hora", "tel_partidas_hora");
  varDouble(fMed, "RSSI", "tel_rssi");

  // Última sessão
  varString(fSes, "Tipo", "ses_tipo");
  varDouble(fSes, "Duracao_s", "ses_duracao_s");
  varDouble(fSes, "Litros_Est", "ses_litros_est");
  varDouble(fSes, "T_Entrada_Med", "ses_t_entrada_med");
  varDouble(fSes, "T_Saida_Med", "ses_t_saida_med");
  varDouble(fSes, "T_Saida_Max", "ses_t_saida_max");
  varDouble(fSes, "Energia_kWh_Est", "ses_energia_kwh_est");
  varDouble(fSes, "Pilha_Min_V", "ses_pilha_min_v");
  varDouble(fSes, "Banhos_Contador", "cnt_banhos");
  varDouble(fSes, "Litros_Acumulados", "acc_litros");

  // Alarmes
  varBool(fAla, "Pilha_Fraca", "alarme_pilha_fraca");
  varBool(fAla, "Sem_Aquecimento", "alarme_sem_aquecimento");

  // Configuração (gravável -> MQTT cmd)
  ["vib_on", "vib_off", "t_on_s", "t_off_s", "vazao_lpm", "delta_aceso",
   "pilha_alarme", "pilha_div", "janela_ign_s", "sem_aquec_s",
   "min_sessao_s", "telem_s", "sondas_inv", "bancada"].forEach(function (p) {
    varDouble(fCfg, p, "cfg_" + p, true);
  });

  // Comando: escrever true reseta os alarmes no ESP32
  namespace.addVariable({
    organizedBy: fCfg,
    browseName: "Reset_Alarmes",
    nodeId: "ns=1;s=Aquecedor.Reset_Alarmes",
    dataType: "Boolean",
    minimumSamplingInterval: 1000,
    accessLevel: "CurrentRead | CurrentWrite",
    userAccessLevel: "CurrentRead | CurrentWrite",
    value: {
      get: function () { return new Variant({ dataType: DataType.Boolean, value: false }); },
      set: function (variant) {
        if (variant.value === true) {
          const pend = ctx.get("cmd_pend") || {};
          pend["reset_alarmes"] = 1;
          ctx.set("cmd_pend", pend);
        }
        return opcua.StatusCodes.Good;
      }
    }
  });

  node.warn("Espaco de enderecos do Aquecedor criado");
  done();
}
