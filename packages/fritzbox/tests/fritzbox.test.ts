import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { mkdtempSync, readFileSync, rmSync } from "node:fs";
import { createServer, type Server } from "node:http";
import { createServer as createTlsServer } from "node:https";
import { tmpdir } from "node:os";
import { join } from "node:path";
import type { AddressInfo } from "node:net";
import { fileURLToPath } from "node:url";
import {
  PackageRunner,
  type PackageToolHandle,
  memoryLogger,
  memoryStore,
  parseManifestText,
  readCode,
} from "@basis-app/packages";
import { serviceProblems } from "../../../scripts/service.ts";
import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { previewText } from "../../../scripts/preview.ts";

/**
 * The fritzbox package in the real runner of @basis-app/packages, against a made-up FRITZ!Box speaking TR-064: the
 * device description, SOAP actions behind HTTP digest authentication, and the list files the box names with a
 * session id. Made-up data only. Needs the module: run code/build.sh first (CI does).
 */
const dir = fileURLToPath(new URL("..", import.meta.url));
const app = { events: {}, rights: {} };
const USER = "custoshome";
const PASSWORD = "made-up-password-789";
const REALM = "F!Box SOAP-Auth";
const NONCE = "0000000000000001";
const SID = "made0up0session0";
const WIFI_KEY = "made-up-wifi-key";
const PPP_USER = "made-up-provider-user";

// HTTP digest authentication is MD5 by protocol (RFC 7616, as the FRITZ!Box asks for it). Like a real server, the
// made-up box keeps only HA1 = MD5(user:realm:password) of its one user, for USER and PASSWORD below.
const HA1 = "6baecd9f019ff7dc08a552d0a0c8799d";
const md5 = (s: string) => createHash("md5").update(s).digest("hex");

/** The services of the made-up box: id, type name, control path. */
const SERVICES: Array<[string, string, string]> = [
  ["DeviceInfo1", "DeviceInfo", "/upnp/control/deviceinfo"],
  ["DeviceConfig1", "DeviceConfig", "/upnp/control/deviceconfig"],
  ["UserInterface1", "UserInterface", "/upnp/control/userif"],
  ["LANConfigSecurity1", "LANConfigSecurity", "/upnp/control/lanconfigsecurity"],
  ["Layer3Forwarding1", "Layer3Forwarding", "/upnp/control/layer3forwarding"],
  ["WANCommonInterfaceConfig1", "WANCommonInterfaceConfig", "/upnp/control/wancommonifconfig1"],
  ["WANDSLInterfaceConfig1", "WANDSLInterfaceConfig", "/upnp/control/wandslifconfig1"],
  ["WANPPPConnection1", "WANPPPConnection", "/upnp/control/wanpppconn1"],
  ["WANIPConnection1", "WANIPConnection", "/upnp/control/wanipconnection1"],
  ["WLANConfiguration1", "WLANConfiguration", "/upnp/control/wlanconfig1"],
  ["WLANConfiguration2", "WLANConfiguration", "/upnp/control/wlanconfig2"],
  ["WLANConfiguration3", "WLANConfiguration", "/upnp/control/wlanconfig3"],
  ["Hosts1", "Hosts", "/upnp/control/hosts"],
  ["X_AVM-DE_HostFilter1", "X_AVM-DE_HostFilter", "/upnp/control/x_hostfilter"],
  ["X_AVM-DE_Homeauto1", "X_AVM-DE_Homeauto", "/upnp/control/x_homeauto"],
  ["X_AVM-DE_OnTel1", "X_AVM-DE_OnTel", "/upnp/control/x_contact"],
  ["X_AVM-DE_TAM1", "X_AVM-DE_TAM", "/upnp/control/x_tam"],
  ["X_AVM-DE_Dect1", "X_AVM-DE_Dect", "/upnp/control/x_dect"],
  ["X_VoIP1", "X_VoIP", "/upnp/control/x_voip"],
];
const type = (name: string) => `urn:dslforum-org:service:${name}:1`;
const DESC = `<?xml version="1.0"?>
<root xmlns="urn:dslforum-org:device-1-0">
<systemVersion><HW>226</HW><Major>8</Major><Minor>2</Minor><Display>226.08.02</Display></systemVersion>
<device><deviceType>urn:dslforum-org:device:InternetGatewayDevice:1</deviceType>
<friendlyName>FRITZ!Box 7590 AX</friendlyName><modelName>FRITZ!Box 7590 AX</modelName>
<serviceList>${SERVICES.map(
  ([id, name, control]) =>
    `<service><serviceType>${type(name)}</serviceType><serviceId>urn:${name}-com:serviceId:${id}</serviceId>` +
    `<controlURL>${control}</controlURL><eventSubURL>/upnp/control/x</eventSubURL>` +
    `<SCPDURL>/${name.toLowerCase()}SCPD.xml</SCPDURL></service>`,
).join("")}</serviceList></device></root>`;

const SCPD_WLAN = `<?xml version="1.0"?><scpd><actionList>
<action><name>SetEnable</name><argumentList><argument><name>NewEnable</name><direction>in</direction></argument></argumentList></action>
<action><name>GetInfo</name><argumentList><argument><name>NewEnable</name><direction>out</direction></argument><argument><name>NewSSID</name><direction>out</direction></argument></argumentList></action>
<action><name>GetSecurityKeys</name><argumentList><argument><name>NewKeyPassphrase</name><direction>out</direction></argument></argumentList></action>
<action><name>SetChannel</name><argumentList><argument><name>NewChannel</name><direction>in</direction></argument></argumentList></action>
</actionList></scpd>`;

const HOSTS = [
  {
    IPAddress: "192.168.178.20",
    MACAddress: "AA:00:00:00:00:01",
    Active: 1,
    HostName: "Laptop",
    InterfaceType: "802.11",
    "X_AVM-DE_Speed": 866,
    "X_AVM-DE_Guest": 0,
    "X_AVM-DE_WANAccess": "granted",
  },
  {
    IPAddress: "192.168.178.30",
    MACAddress: "AA:00:00:00:00:02",
    Active: 1,
    HostName: "NAS",
    InterfaceType: "Ethernet",
    "X_AVM-DE_Port": 1,
    "X_AVM-DE_Speed": 1000,
    "X_AVM-DE_WANAccess": "granted",
  },
  {
    IPAddress: "192.168.179.5",
    MACAddress: "AA:00:00:00:00:03",
    Active: 1,
    HostName: "Visitor phone",
    InterfaceType: "802.11",
    "X_AVM-DE_Guest": 1,
    "X_AVM-DE_WANAccess": "denied",
  },
  {
    IPAddress: "192.168.178.40",
    MACAddress: "AA:00:00:00:00:04",
    Active: 0,
    HostName: "Old tablet",
    InterfaceType: "802.11",
  },
  {
    IPAddress: "192.168.178.2",
    MACAddress: "AA:00:00:00:00:05",
    Active: 1,
    HostName: "fritz.repeater",
    InterfaceType: "802.11",
    "X_AVM-DE_Model": "FRITZ!Repeater 3000 AX",
    "X_AVM-DE_UpdateAvailable": 1,
  },
];
const xmlItems = (rows: Array<Record<string, unknown>>, tag = "Item") =>
  rows
    .map(
      (r) =>
        `<${tag}>${Object.entries(r)
          .map(([k, v]) => `<${k}>${v}</${k}>`)
          .join("")}</${tag}>`,
    )
    .join("");
const CALLS = `<?xml version="1.0" encoding="utf-8"?><root><timestamp>1</timestamp>${xmlItems(
  [
    {
      Id: 3,
      Type: 2,
      Caller: "0123 5550101",
      Called: "0123 5550000",
      Name: "Made-up Plumber",
      Device: "",
      Date: "13.12.26 18:02",
      Duration: "0:00",
    },
    {
      Id: 2,
      Type: 3,
      Caller: "0123 5550000",
      Called: "0123 5550202",
      Name: "",
      Device: "Handset kitchen",
      Date: "13.12.26 09:15",
      Duration: "0:12",
    },
    {
      Id: 1,
      Type: 1,
      Caller: "",
      Called: "0123 5550000",
      Name: "",
      Device: "Handset kitchen",
      Date: "12.12.26 20:40",
      Duration: "0:03",
    },
  ],
  "Call",
)}</root>`;
const MESSAGES = `<?xml version="1.0"?><Root>${xmlItems(
  [
    {
      Index: 0,
      Tam: 0,
      Called: "0123 5550000",
      Date: "13.12.26 18:03",
      Duration: "0:01",
      Name: "Made-up Plumber",
      New: 1,
      Number: "0123 5550101",
      Path: `/download.lua?path=/data/tam/rec/rec.0.000&amp;sid=${SID}`,
    },
  ],
  "Message",
)}</Root>`;
const MESH = {
  schema_version: "5.6.1",
  nodes: [
    {
      uid: "n-1",
      device_name: "fritz.box",
      device_model: "FRITZ!Box 7590 AX",
      device_firmware_version: "8.02",
      is_meshed: true,
      mesh_role: "master",
      node_interfaces: [],
    },
    {
      uid: "n-2",
      device_name: "fritz.repeater",
      device_model: "FRITZ!Repeater 3000 AX",
      device_firmware_version: "8.00",
      is_meshed: true,
      mesh_role: "slave",
      node_interfaces: [
        {
          name: "AP:5G:0",
          type: "WLAN",
          node_links: [
            {
              state: "CONNECTED",
              node_1_uid: "n-1",
              node_2_uid: "n-2",
              cur_data_rate_rx: 1200000,
              cur_data_rate_tx: 960000,
            },
            { state: "CONNECTED", node_1_uid: "n-2", node_2_uid: "n-9" },
          ],
        },
      ],
    },
    { uid: "n-9", device_name: "Laptop", is_meshed: false, mesh_role: "unknown" },
  ],
};
const SMART = [
  {
    NewAIN: "11657 0000001",
    NewDeviceName: "Coffee machine",
    NewProductName: "FRITZ!DECT 200",
    NewPresent: "CONNECTED",
    NewSwitchIsEnabled: "ENABLED",
    NewSwitchState: "ON",
    NewSwitchLock: 0,
    NewMultimeterIsEnabled: "ENABLED",
    NewMultimeterIsValid: "VALID",
    NewMultimeterPower: 123456,
    NewMultimeterEnergy: 45678,
    NewTemperatureIsEnabled: "ENABLED",
    NewTemperatureIsValid: "VALID",
    NewTemperatureCelsius: 215,
    NewHkrIsEnabled: "DISABLED",
  },
  {
    NewAIN: "13979 0000002",
    NewDeviceName: "Radiator living room",
    NewProductName: "FRITZ!DECT 301",
    NewPresent: "CONNECTED",
    NewSwitchIsEnabled: "DISABLED",
    NewMultimeterIsEnabled: "DISABLED",
    NewTemperatureIsEnabled: "ENABLED",
    NewTemperatureIsValid: "VALID",
    NewTemperatureCelsius: 198,
    NewHkrIsEnabled: "ENABLED",
    NewHkrIsValid: "VALID",
    NewHkrIsTemperature: 200,
    NewHkrSetVentilStatus: "TEMP",
    NewHkrSetTemperature: 210,
    NewHkrComfortTemperature: 215,
    NewHkrReduceTemperature: 170,
  },
];

type Answer = Record<string, string | number> | { fault: number; why: string };
const wlanOn: Record<string, number> = {
  WLANConfiguration1: 1,
  WLANConfiguration2: 1,
  WLANConfiguration3: 0,
};
type Handler = (a: Map<string, string>) => Answer;
/** The registration of the three made-up numbers, by their index. */
const REGISTERED = ["registered", "registered", "disabled"];
const NUMBERS = REGISTERED.map(
  (_, i) =>
    `<Item><Number>555000${i}</Number><Type>eVoIP</Type><Index>${i}</Index><Name>${i ? "" : "Home"}</Name></Item>`,
).join("");
let connected = "Connected";
let phoneRight = true;
const ACTIONS = new Map<string, Handler>(
  Object.entries({
    "DeviceInfo1#GetInfo": () => ({
      NewManufacturerName: "AVM",
      NewModelName: "FRITZ!Box 7590 AX",
      NewSoftwareVersion: "226.08.02",
      NewUpTime: 3 * 86400 + 7200,
    }),
    "DeviceInfo1#GetDeviceLog": () => ({
      NewDeviceLog:
        "13.12.26 18:00:01 Internet connection established.\n13.12.26 17:59:40 Wi-Fi device signed off.\n13.12.26 07:00:00 Time synchronised.",
    }),
    "UserInterface1#GetInfo": () => ({
      NewUpgradeAvailable: 1,
      "NewX_AVM-DE_Version": "226.08.03",
    }),
    "LANConfigSecurity1#X_AVM-DE_GetUserList": () => ({
      "NewX_AVM-DE_UserList": `&lt;List&gt;&lt;Username last="0"&gt;other&lt;/Username&gt;&lt;Username last="1"&gt;${USER}&lt;/Username&gt;&lt;/List&gt;`,
    }),
    "Layer3Forwarding1#GetDefaultConnectionService": () => ({
      NewDefaultConnectionService: "1.WANPPPConnection.1",
    }),
    "WANCommonInterfaceConfig1#GetCommonLinkProperties": () => ({
      NewWANAccessType: "DSL",
      NewLayer1UpstreamMaxBitRate: 40_000_000,
      NewLayer1DownstreamMaxBitRate: 250_000_000,
      NewPhysicalLinkStatus: "Up",
    }),
    "WANPPPConnection1#GetInfo": () => ({
      NewEnable: 1,
      NewConnectionStatus: connected,
      NewUptime: 7260,
      NewExternalIPAddress: "203.0.113.7",
      NewUserName: PPP_USER,
    }),
    "WANIPConnection1#X_AVM-DE_GetExternalIPv6Address": () => ({
      NewExternalIPv6Address: "2001:db8::7",
    }),
    "WANPPPConnection1#GetPortMappingNumberOfEntries": () => ({ NewPortMappingNumberOfEntries: 1 }),
    "WANPPPConnection1#GetGenericPortMappingEntry": () => ({
      NewRemoteHost: "0.0.0.0",
      NewExternalPort: 8443,
      NewProtocol: "TCP",
      NewInternalPort: 443,
      NewInternalClient: "192.168.178.30",
      NewEnabled: 1,
      NewPortMappingDescription: "NAS",
    }),
    "WANPPPConnection1#ForceTermination": () => ({}),
    "Hosts1#X_AVM-DE_GetHostListPath": () => ({
      "NewX_AVM-DE_HostListPath": `/devicehostlist.lua?sid=${SID}`,
    }),
    "Hosts1#X_AVM-DE_GetMeshListPath": () => ({
      "NewX_AVM-DE_MeshListPath": `/meshlist.lua?sid=${SID}`,
    }),
    "Hosts1#X_AVM-DE_WakeOnLANByMACAddress": () => ({}),
    "Hosts1#X_AVM-DE_SetHostNameByMACAddress": () => ({}),
    "X_AVM-DE_HostFilter1#GetWANAccessByIP": (a) => ({
      NewDisallow: a.get("NewIPv4Address") === "192.168.179.5" ? 1 : 0,
      NewWANAccess: a.get("NewIPv4Address") === "192.168.179.5" ? "denied" : "granted",
    }),
    "X_AVM-DE_HostFilter1#DisallowWANAccessByIP": () => ({}),
    "X_AVM-DE_Homeauto1#GetGenericDeviceInfos": (a) =>
      SMART[Number(a.get("NewIndex"))] ?? { fault: 713, why: "SpecifiedArrayIndexInvalid" },
    "X_AVM-DE_Homeauto1#SetSwitch": () => ({}),
    "X_AVM-DE_OnTel1#GetCallList": () => ({
      NewCallListURL: `https://fritz.box:49443/calllist.lua?sid=${SID}`,
    }),
    "X_AVM-DE_TAM1#GetList": () => ({
      NewTAMList:
        "&lt;List&gt;&lt;Item&gt;&lt;Index&gt;0&lt;/Index&gt;&lt;Display&gt;1&lt;/Display&gt;&lt;Enable&gt;1&lt;/Enable&gt;&lt;Name&gt;Answering machine&lt;/Name&gt;&lt;/Item&gt;&lt;/List&gt;",
    }),
    "X_AVM-DE_TAM1#GetMessageList": () => ({
      NewURL: `/tamcalllist.lua?sid=${SID}&amp;tamindex=0`,
    }),
    "WANDSLInterfaceConfig1#GetInfo": () => ({
      NewStatus: "Up",
      NewDownstreamCurrRate: 116_800,
      NewUpstreamCurrRate: 46_720,
      NewDownstreamNoiseMargin: 95,
      NewUpstreamNoiseMargin: 60,
    }),
    "X_VoIP1#X_AVM-DE_GetNumbers": () =>
      phoneRight
        ? {
            NewNumberList: `<List>${NUMBERS}</List>`
              .replaceAll("<", "&lt;")
              .replaceAll(">", "&gt;"),
          }
        : { fault: 606, why: "Action not authorized" },
    "X_VoIP1#X_AVM-DE_GetVoIPStatus": (a) => ({
      "NewX_AVM-DE_VoIPStatus": REGISTERED[Number(a.get("NewVoIPAccountIndex"))] ?? "unknown",
    }),
    "X_AVM-DE_Dect1#GetNumberOfDectEntries": () => ({ NewNumberOfEntries: 1 }),
    "X_AVM-DE_Dect1#GetGenericDectEntry": () => ({
      NewID: 1,
      NewActive: 1,
      NewName: "Handset kitchen",
      NewModel: "FRITZ!Fon C6",
      NewUpdateAvailable: 0,
    }),
    "DeviceConfig1#Reboot": () => ({}),
  } satisfies Record<string, Handler>),
);
for (const [id, ssid, channel, clients, ap] of [
  ["WLANConfiguration1", "Home", 6, 2, "normal"],
  ["WLANConfiguration2", "Home", 36, 1, "normal"],
  ["WLANConfiguration3", "Guests", 6, 0, "guest"],
] as const) {
  ACTIONS.set(`${id}#GetInfo`, () => ({
    NewEnable: wlanOn[id]!,
    NewStatus: wlanOn[id] ? "Up" : "Disabled",
    NewSSID: ssid,
    NewChannel: channel,
    NewStandard: "ax",
    "NewX_AVM-DE_PreSharedKey": WIFI_KEY,
  }));
  ACTIONS.set(`${id}#X_AVM-DE_GetWLANExtInfo`, () => ({ "NewX_AVM-DE_APType": ap }));
  ACTIONS.set(`${id}#GetTotalAssociations`, () => ({ NewTotalAssociations: clients }));
  ACTIONS.set(`${id}#GetSecurityKeys`, () => ({ NewKeyPassphrase: WIFI_KEY, NewWEPKey0: "" }));
  ACTIONS.set(`${id}#SetEnable`, (a) => {
    wlanOn[id] = Number(a.get("NewEnable"));
    return {};
  });
}
ACTIONS.set("WLANConfiguration2#GetSpecificAssociatedDeviceInfo", (a) =>
  a.get("NewAssociatedDeviceMACAddress") === "AA:00:00:00:00:01"
    ? {
        NewAssociatedDeviceIPAddress: "192.168.178.20",
        "NewX_AVM-DE_SignalStrength": 61,
        "NewX_AVM-DE_Speed": 866,
      }
    : { fault: 714, why: "NoSuchEntryInArray" },
);

let server: Server;
let box: string;
let password = PASSWORD;
let userSetting = USER;
/** Another address for the settings than the made-up box: a self-signed HTTPS box, a closed port. */
let addressSetting = "";
let tlsServer: Server;
let tlsBox: string;
let closedBox: string;
let certDir: string;
const asked: string[] = [];
/** Every action that is no Get…, as service#action with its arguments. */
const changes: string[] = [];
let tools: Map<string, PackageToolHandle>;
const answers: string[] = [];

/** Checks a digest Authorization header as the FRITZ!Box does. */
function signedIn(header: string | undefined, uri: string): boolean {
  if (!header?.startsWith("Digest ")) return false;
  // A Map, not an object, and no regex: the header comes off the wire.
  const p = new Map<string, string>();
  for (const part of header.slice(7).split(", ")) {
    const eq = part.indexOf("=");
    if (eq < 1) continue;
    const v = part.slice(eq + 1);
    p.set(part.slice(0, eq), v.startsWith('"') && v.endsWith('"') ? v.slice(1, -1) : v);
  }
  const g = (k: string) => p.get(k) ?? "";
  if (g("realm") !== REALM || g("nonce") !== NONCE || g("uri") !== uri || g("qop") !== "auth")
    return false;
  const expected = md5(`${HA1}:${NONCE}:${g("nc")}:${g("cnonce")}:auth:${md5(`POST:${uri}`)}`);
  return g("username") === USER && g("response") === expected;
}

const envelope = (body: string) =>
  `<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" s:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>${body}</s:Body></s:Envelope>`;
const fault = (code: number, why: string) =>
  envelope(
    `<s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail><UPnPError xmlns="urn:dslforum-org:control-1-0"><errorCode>${code}</errorCode><errorDescription>${why}</errorDescription></UPnPError></detail></s:Fault>`,
  );

/** The arguments inside <u:Action>…</u:Action>, as a Map (names come off the wire), read without a regex. */
function soapArgs(body: string, action: string): Map<string, string> {
  const args = new Map<string, string>();
  const open = body.indexOf(`<u:${action} `);
  const start = open < 0 ? -1 : body.indexOf(">", open) + 1;
  const end = body.indexOf(`</u:${action}>`);
  if (start <= 0 || end < start) return args;
  const inner = body.slice(start, end);
  for (let i = inner.indexOf("<"); i >= 0; i = inner.indexOf("<", i + 1)) {
    const close = inner.indexOf(">", i);
    if (close < 0 || inner[i + 1] === "/") continue;
    const name = inner.slice(i + 1, close);
    const stop = inner.indexOf(`</${name}>`, close);
    if (stop < 0) continue;
    args.set(name, inner.slice(close + 1, stop));
    i = stop;
  }
  return args;
}

beforeAll(async () => {
  server = createServer((req, res) => {
    let body = "";
    req.on("data", (c) => (body += c));
    req.on("end", () => {
      const url = new URL(req.url ?? "/", "http://box");
      asked.push(`${req.method} ${url.pathname}`);
      const xml = (status: number, b: string) => {
        res.writeHead(status, { "content-type": 'text/xml; charset="utf-8"' }).end(b);
      };
      if (req.method === "GET") {
        if (url.pathname === "/tr64desc.xml") return xml(200, DESC);
        if (url.pathname === "/wlanconfigurationSCPD.xml") return xml(200, SCPD_WLAN);
        const sid = url.searchParams.get("sid") === SID;
        if (url.pathname === "/devicehostlist.lua" && sid)
          return xml(200, `<?xml version="1.0"?><List>${xmlItems(HOSTS)}</List>`);
        if (url.pathname === "/calllist.lua" && sid) {
          expect(url.searchParams.get("days")).toBe("7");
          return xml(200, CALLS);
        }
        if (url.pathname === "/tamcalllist.lua" && sid) return xml(200, MESSAGES);
        if (url.pathname === "/meshlist.lua" && sid) {
          res.writeHead(200, { "content-type": "application/json" }).end(JSON.stringify(MESH));
          return;
        }
        return xml(404, "<html>404 Not Found</html>");
      }
      const service = SERVICES.find(([, , control]) => control === url.pathname);
      const soapaction = String(req.headers.soapaction ?? "");
      const [stype, action] = soapaction.split("#");
      if (!service || stype !== type(service[1]) || !action) return xml(404, "<html>404</html>");
      const key = `${service[0]}#${action}`;
      const free = key === "LANConfigSecurity1#X_AVM-DE_GetUserList";
      if (!free && !signedIn(req.headers.authorization, url.pathname)) {
        res
          .writeHead(401, {
            "www-authenticate": `Digest realm="${REALM}", nonce="${NONCE}", algorithm=MD5, qop="auth"`,
          })
          .end("<html>401 Unauthorized</html>");
        return;
      }
      const args = soapArgs(body, action);
      if (!/^(X_AVM-DE_)?Get/.test(action))
        changes.push(`${key} ${JSON.stringify(Object.fromEntries(args))}`);
      const handler = ACTIONS.get(key);
      if (typeof handler !== "function") return xml(500, fault(401, "Invalid Action"));
      const a = handler(args);
      if ("fault" in a && typeof a.fault === "number")
        return xml(500, fault(a.fault, String((a as { why: string }).why)));
      const out = Object.entries(a)
        .map(([k, v]) => `<${k}>${v}</${k}>`)
        .join("");
      xml(200, envelope(`<u:${action}Response xmlns:u="${stype}">${out}</u:${action}Response>`));
    });
  });
  await new Promise<void>((done) => server.listen(0, "127.0.0.1", done));
  box = `http://127.0.0.1:${(server.address() as AddressInfo).port}`;

  // A box with its own self-signed certificate, made for the test with openssl; nothing is kept.
  certDir = mkdtempSync(join(tmpdir(), "fritzbox-cert-"));
  execFileSync(
    "openssl",
    ["req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:P-256", "-nodes"].concat([
      "-keyout",
      join(certDir, "box.key"),
      "-out",
      join(certDir, "box.crt"),
      "-days",
      "2",
      "-subj",
      "/CN=fritz.box",
    ]),
    { stdio: "ignore" },
  );
  tlsServer = createTlsServer(
    { key: readFileSync(join(certDir, "box.key")), cert: readFileSync(join(certDir, "box.crt")) },
    (_req, res) => res.end("<root/>"),
  );
  await new Promise<void>((done) => tlsServer.listen(0, "127.0.0.1", done));
  tlsBox = `https://127.0.0.1:${(tlsServer.address() as AddressInfo).port}`;
  // A port where nothing listens: opened once for a free number, then closed.
  const free = createServer();
  await new Promise<void>((done) => free.listen(0, "127.0.0.1", done));
  closedBox = `http://127.0.0.1:${(free.address() as AddressInfo).port}`;
  await new Promise<void>((done) => free.close(() => done()));

  const manifest = parseManifestText(readFileSync(`${dir}/manifest.yaml`, "utf8")).value;
  const { code, problems } = readCode((manifest as { code: unknown }).code, app);
  expect(code).not.toBeNull();
  expect(problems).toEqual([]);
  let module: Uint8Array;
  try {
    module = readFileSync(`${dir}/code/fritzbox.wasm`);
  } catch {
    throw new Error("Build the module first: WASI_SDK=… bash code/build.sh in packages/fritzbox");
  }
  const runner = new PackageRunner({
    app,
    accounts: {
      ensure: async (p) => ({ id: `svc-${p.id}` }),
      remove: async () => {},
      paused: async () => false,
      call: async () => ({ status: 403, body: new Uint8Array() }),
    },
    store: memoryStore(),
    logger: memoryLogger(),
    limits: { seconds: 10 },
  });
  runner.useSettings(async () => ({ address: addressSetting || box, user: userSetting, password }));
  await runner.load([
    {
      id: "fritzbox",
      name: "FRITZ!Box",
      version: "0.1.1",
      module,
      code: code!,
      confirmed: [box, tlsBox, closedBox],
    },
  ]);
  tools = new Map(runner.tools().map((t) => [t.name, t]));
});
afterAll(async () => {
  await new Promise<void>((done) => server.close(() => done()));
  await new Promise<void>((done) => tlsServer.close(() => done()));
  rmSync(certDir, { recursive: true, force: true });
});

const run = async (name: string, input: Record<string, unknown> = {}) => {
  const { text } = await tools.get(name)!.run(input);
  answers.push(text);
  return text;
};
const preview = async (input: Record<string, unknown>) => {
  const text = await previewText(tools.get("fritzbox.box.change")!, input);
  answers.push(text);
  return text;
};

describe("fritzbox package", () => {
  it("offers few tools: seven read, one write with a preview", () => {
    expect([...tools.keys()].sort()).toEqual([
      "fritzbox.box.change",
      "fritzbox.box.read",
      "fritzbox.devices.list",
      "fritzbox.overview",
      "fritzbox.service.items",
      "fritzbox.service.phones",
      "fritzbox.service.sensors",
      "fritzbox.service.wifi",
    ]);
    for (const [name, t] of tools) {
      const write = name.endsWith(".change");
      expect(t.kind, name).toBe(write ? "write" : "read");
      expect(Boolean(t.preview), name).toBe(write);
    }
  });

  it("gives the overview, signed in with digest authentication", async () => {
    expect(await run("fritzbox.overview")).toBe(
      "FRITZ!Box 7590 AX, FRITZ!OS 226.08.02, up 3d 2h\n" +
        "Update: FRITZ!OS 226.08.03 is available\n" +
        "Internet: connected over DSL for 2h 1min, IP 203.0.113.7, IPv6 2001:db8::7, line 250.0 Mbit/s down / 40.0 Mbit/s up\n" +
        "Wi-Fi:\n" +
        '  "Home" 2.4 GHz: on, channel 6, 802.11ax, 2 devices [WLANConfiguration1]\n' +
        '  "Home" 5 GHz: on, channel 36, 802.11ax, 1 device [WLANConfiguration2]\n' +
        '  "Guests" 2.4 GHz (guest): off [WLANConfiguration3]\n' +
        "Devices: 4 online of 5 known (1 LAN, 3 Wi-Fi, 1 guest), 1 without internet\n" +
        "DECT: 1 handset\n" +
        "More: fritzbox.devices.list, fritzbox.box.read (area)\n",
    );
  });

  it("gives the public addresses as data, for scripts", async () => {
    expect((await tools.get("fritzbox.overview")!.run({})).data).toEqual({
      internet: { connected: true, ipv4: "203.0.113.7", ipv6: "2001:db8::7" },
    });
  });

  describe("service 1", () => {
    type Data = { items: Array<Record<string, unknown>>; sensors: Array<Record<string, unknown>> };
    const service = async (tool: string) => {
      const r = await tools.get(`fritzbox.service.${tool}`)!.run({});
      const question = tool === "items" ? "items" : "sensors";
      expect(serviceProblems(question, r.data, tool === "items" ? "fritzbox" : undefined)).toEqual(
        [],
      );
      return { ...r, data: r.data as Data };
    };

    it("says how the box, the internet and the telephony are doing", async () => {
      const { data } = await service("items");
      expect(data.items).toEqual([
        {
          id: "fritzbox:box",
          name: "FRITZ!Box 7590 AX",
          kind: "device",
          status: "ok",
          reasons: [],
          version: "8.02",
          reported: { update: true, version: "8.03" },
        },
        {
          id: "fritzbox:internet",
          name: "Internet",
          kind: "other",
          status: "ok",
          reasons: [],
          version: null,
        },
        {
          id: "fritzbox:telephony",
          name: "Telephony",
          kind: "other",
          status: "ok",
          reasons: [],
          version: null,
        },
      ]);
    });

    it("names what is wrong, without the numbers themselves", async () => {
      connected = "Connecting";
      REGISTERED[1] = "not registered";
      try {
        const { data } = await service("items");
        expect(data.items.slice(1)).toMatchObject([
          { status: "down", reasons: [{ id: "internet_down", detail: "Connecting" }] },
          { status: "degraded", reasons: [{ id: "number_not_registered", detail: "1 of 2" }] },
        ]);
        expect(JSON.stringify(data)).not.toContain("5550001");
      } finally {
        connected = "Connected";
        REGISTERED[1] = "registered";
      }
      phoneRight = false;
      try {
        expect((await service("items")).data.items[2]).toMatchObject({
          status: "unknown",
          reasons: [{ id: "access_denied" }],
        });
      } finally {
        phoneRight = true;
      }
    });

    it("measures the line, and keeps Wi-Fi names and phone numbers in tools of their own", async () => {
      const line = await service("sensors");
      expect(line.data.sensors.map((s) => [s.id, s.value, s.unit])).toEqual([
        ["fritzbox:uptime", 3 * 86400 + 7200, "s"],
        ["fritzbox:internet/connected", true, null],
        ["fritzbox:internet/uptime", 7260, "s"],
        ["fritzbox:internet/download", 116.8, "Mbit/s"],
        ["fritzbox:internet/upload", 46.72, "Mbit/s"],
        ["fritzbox:internet/noise_margin_down", 9.5, "dB"],
        ["fritzbox:internet/noise_margin_up", 6, "dB"],
        ["fritzbox:devices_online", 4, null],
      ]);
      const wifi = await service("wifi");
      expect(wifi.data.sensors.map((s) => [s.name, s.value])).toEqual([
        ["Home 2.4 GHz switched on", true],
        ["Devices in Home 2.4 GHz", 2],
        ["Home 5 GHz switched on", true],
        ["Devices in Home 5 GHz", 1],
        ["Guests 2.4 GHz switched on", false],
        ["Devices in Guests 2.4 GHz", 0],
      ]);
      const phones = await service("phones");
      expect(phones.data.sensors.map((s) => [s.name, s.value, s.normal])).toEqual([
        ["Number 5550000 (Home) registered", true, { is: true }],
        ["Number 5550001 registered", true, { is: true }],
        ["Handset Handset kitchen connected", true, { is: true }],
      ]);
      const open = JSON.stringify(line.data) + JSON.stringify((await service("items")).data);
      expect(open).not.toMatch(/555000|Guests|kitchen/);
      expect(JSON.stringify(wifi.data)).not.toContain(WIFI_KEY);
    });

    it("names its web interface for the browser, not the port of TR-064", async () => {
      try {
        for (const [setting, address] of [
          ["https://192.168.178.1:49443", "http://192.168.178.1"],
          ["http://fritz.box:49000", "http://fritz.box"],
          ["https://box.example.org:49443", undefined],
        ] as const) {
          addressSetting = setting;
          for (const tool of ["items", "sensors", "wifi", "phones"])
            expect(((await service(tool)).data as { address?: string }).address).toBe(address);
        }
      } finally {
        addressSetting = "";
      }
    });

    it("says why the box cannot be read, instead of guessing", async () => {
      const why = async () => {
        const r = await service("items");
        expect(r.failed).toBe(true);
        expect(r.data.items).toHaveLength(1);
        expect((await service("phones")).data.sensors).toEqual([]);
        return [r.data.items[0]!.status, r.data.items[0]!.reasons];
      };
      try {
        addressSetting = closedBox;
        expect(await why()).toEqual(["down", [{ id: "not_reachable" }]]);
        addressSetting = tlsBox;
        expect(await why()).toEqual(["unknown", [{ id: "certificate_changed" }]]);
        addressSetting = "";
        password = "wrong";
        expect(await why()).toEqual(["unknown", [{ id: "access_denied" }]]);
      } finally {
        addressSetting = "";
        password = PASSWORD;
      }
    });
  });

  it("lists the devices of the home network, one in detail", async () => {
    const list = await run("fritzbox.devices.list");
    expect(list).toBe(
      "Laptop  192.168.178.20  AA:00:00:00:00:01  Wi-Fi 866 Mbit/s\n" +
        "NAS  192.168.178.30  AA:00:00:00:00:02  LAN 1 1000 Mbit/s\n" +
        "Visitor phone  192.168.179.5  AA:00:00:00:00:03  Wi-Fi  guest  internet blocked\n" +
        "fritz.repeater  192.168.178.2  AA:00:00:00:00:05  Wi-Fi  (FRITZ!Repeater 3000 AX)\n" +
        "(1 known device offline; all: true lists them too)\n",
    );
    expect(await run("fritzbox.devices.list", { all: true, query: "tablet" })).toBe(
      "Old tablet  192.168.178.40  AA:00:00:00:00:04  offline\n",
    );
    const one = await run("fritzbox.devices.list", { device: "aa-00-00-00-00-01" });
    expect(one).toContain("Laptop  192.168.178.20");
    expect(one).toContain('Wi-Fi "Home" 5 GHz:\n  NewAssociatedDeviceIPAddress: 192.168.178.20\n');
    expect(one).toContain("NewX_AVM-DE_SignalStrength: 61");
    expect(await run("fritzbox.devices.list", { device: "o" })).toContain("Several devices fit");
  });

  it("reads the areas and hides secrets", async () => {
    const wlan = await run("fritzbox.box.read", { area: "wlan" });
    expect(wlan).toContain('"Guests" 2.4 GHz (guest): off [WLANConfiguration3]\n');
    expect(wlan).toContain("NewX_AVM-DE_PreSharedKey: (hidden)");
    const internet = await run("fritzbox.box.read", { area: "internet" });
    expect(internet).toContain("WANPPPConnection1 GetInfo\n");
    expect(internet).toContain("NewUserName: (hidden)");
    expect(internet).not.toContain("WANDSLInterfaceConfig1 GetInfo\n  (nothing)");
    expect(await run("fritzbox.box.read", { area: "calls" })).toBe(
      "13.12.26 18:02  missed  from 0123 5550101 (Made-up Plumber)  on 0123 5550000\n" +
        "13.12.26 09:15  outgoing  to 0123 5550202  on 0123 5550000  via Handset kitchen  0:12\n" +
        "12.12.26 20:40  incoming  from (number withheld)  on 0123 5550000  via Handset kitchen  0:03\n",
    );
    expect(await run("fritzbox.box.read", { area: "calls", kind: "missed" })).toBe(
      "13.12.26 18:02  missed  from 0123 5550101 (Made-up Plumber)  on 0123 5550000\n",
    );
    expect(await run("fritzbox.box.read", { area: "calls", limit: 1 })).toContain("(2 more;");
    expect(await run("fritzbox.box.read", { area: "smarthome" })).toBe(
      "Coffee machine (FRITZ!DECT 200, AIN 11657 0000001), switch ON, power 1234.56 W, energy 45.678 kWh, temperature 21.5 °C\n" +
        "Radiator living room (FRITZ!DECT 301, AIN 13979 0000002), temperature 19.8 °C, radiator now 20.0 °C, set 21.0 °C, comfort 21.5 °C, reduced 17.0 °C\n",
    );
    expect(await run("fritzbox.box.read", { area: "answering_machine" })).toBe(
      "Answering machine:\n  13.12.26 18:03  from 0123 5550101 (Made-up Plumber)  0:01  new\n",
    );
    expect(await run("fritzbox.box.read", { area: "log", limit: 2 })).toBe(
      "13.12.26 18:00:01 Internet connection established.\n13.12.26 17:59:40 Wi-Fi device signed off.\n",
    );
    expect(await run("fritzbox.box.read", { area: "mesh" })).toBe(
      "fritz.box (FRITZ!Box 7590 AX), firmware 8.02, mesh master\n" +
        "fritz.repeater (FRITZ!Repeater 3000 AX), firmware 8.00, mesh repeater\n" +
        "  link over WLAN AP:5G:0 to fritz.box, 1.2 Gbit/s / 960.0 Mbit/s\n" +
        "1 other device in the home network (fritzbox.devices.list)\n",
    );
    const ports = await run("fritzbox.box.read", { area: "ports" });
    expect(ports).toContain('TCP 8443 -> 192.168.178.30:443  "NAS"');
    expect(ports).toContain("above all an Exposed Host");
    expect(await run("fritzbox.box.read", { area: "dect" })).toBe(
      "DECT handsets: 1\n  Handset kitchen (FRITZ!Fon C6)\n",
    );
    expect(await run("fritzbox.box.read", { area: "firmware" })).toContain(
      "fritz.repeater FRITZ!Repeater 3000 AX",
    );
  });

  it("reaches the whole TR-064: find and any reading action", async () => {
    const found = await run("fritzbox.box.read", { find: "enable", service: "WLANConfiguration3" });
    expect(found).toContain(
      "WLANConfiguration3 SetEnable (change: fritzbox.box.change)\n  in: NewEnable",
    );
    expect(found).toContain("WLANConfiguration3 GetInfo (read: fritzbox.box.read)");
    expect(
      await run("fritzbox.box.read", {
        service: "WLANConfiguration1",
        soap_action: "GetSecurityKeys",
      }),
    ).toBe("WLANConfiguration1 GetSecurityKeys\n  NewKeyPassphrase: (hidden)\n");
    expect(
      await run("fritzbox.box.read", { service: "WLANConfiguration1", soap_action: "SetEnable" }),
    ).toContain("only reading actions");
    expect(
      await run("fritzbox.box.read", {
        service: "WLANConfiguration1",
        soap_action: "GetInfo",
        arguments: { NewIndex: 1 },
      }),
    ).toContain("takes no argument NewIndex");
    expect(changes).toEqual([]);
  });

  it("previews a change without making it", async () => {
    expect(await preview({ action: "wlan_on", wlan: "guest" })).toBe(
      'Would switch on: "Guests" 2.4 GHz (guest): off [WLANConfiguration3]\n',
    );
    expect(await preview({ action: "wlan_off", wlan: "Home" })).toContain(
      '"Home" 5 GHz: on, channel 36, 802.11ax, 1 device [WLANConfiguration2]. 1 device loses the connection',
    );
    expect(await preview({ action: "internet_block", device: "laptop" })).toBe(
      "Would block the internet for Laptop (192.168.178.20); now it is allowed. The home network stays reachable for it.\n",
    );
    expect(await preview({ action: "switch_off", switch: "coffee" })).toBe(
      "Would switch Coffee machine off (AIN 11657 0000001); now ON.\n",
    );
    expect(await preview({ action: "reconnect" })).toContain("(now 203.0.113.7)");
    expect(await preview({ action: "reboot" })).toContain("Would restart FRITZ!Box 7590 AX");
    expect(
      await preview({
        action: "call",
        service: "WLANConfiguration1",
        soap_action: "SetChannel",
        arguments: { NewChannel: 11 },
      }),
    ).toBe(
      "Would call WLANConfiguration1 SetChannel with NewChannel=11.\nIt takes: NewChannel; it answers: -.\n",
    );
    expect(
      await preview({ action: "call", service: "DeviceConfig1", soap_action: "FactoryReset" }),
    ).toContain("never done");
    expect(
      await preview({
        action: "call",
        service: "WLANConfiguration1",
        soap_action: "SetChannel",
        arguments: { NewChannel: "(hidden)" },
      }),
    ).toContain('holds "(hidden)"');
    expect(changes).toEqual([]);
  });

  it("makes the change once confirmed", async () => {
    expect(await run("fritzbox.box.change", { action: "wlan_on", wlan: "3" })).toBe(
      'Switched on: "Guests" 2.4 GHz (guest)\n',
    );
    expect(await run("fritzbox.box.change", { action: "device_wake", device: "NAS" })).toContain(
      "Sent a wake-up packet to NAS",
    );
    expect(
      await run("fritzbox.box.change", {
        action: "device_rename",
        device: "laptop",
        name: "Laptop Kim",
      }),
    ).toBe('Renamed Laptop to "Laptop Kim".\n');
    expect(
      await run("fritzbox.box.change", { action: "internet_allow", device: "192.168.179.5" }),
    ).toBe("Internet allowed for Visitor phone (192.168.179.5).\n");
    expect(
      await run("fritzbox.box.change", { action: "switch_toggle", switch: "11657 0000001" }),
    ).toBe("Switched Coffee machine over.\n");
    expect(await run("fritzbox.box.change", { action: "reconnect" })).toContain(
      "connects to the internet anew",
    );
    expect(
      await run("fritzbox.box.change", {
        action: "call",
        service: "WLANConfiguration2",
        soap_action: "SetEnable",
        arguments: { NewEnable: false },
      }),
    ).toBe("Done: WLANConfiguration2 SetEnable\n  (nothing)\n");
    expect(changes).toEqual([
      'WLANConfiguration3#SetEnable {"NewEnable":"1"}',
      'Hosts1#X_AVM-DE_WakeOnLANByMACAddress {"NewMACAddress":"AA:00:00:00:00:02"}',
      'Hosts1#X_AVM-DE_SetHostNameByMACAddress {"NewMACAddress":"AA:00:00:00:00:01","NewHostName":"Laptop Kim"}',
      'X_AVM-DE_HostFilter1#DisallowWANAccessByIP {"NewIPv4Address":"192.168.179.5","NewDisallow":"0"}',
      'X_AVM-DE_Homeauto1#SetSwitch {"NewAIN":"11657 0000001","NewSwitchState":"TOGGLE"}',
      "WANPPPConnection1#ForceTermination {}",
      'WLANConfiguration2#SetEnable {"NewEnable":"0"}',
    ]);
    expect(wlanOn).toEqual({ WLANConfiguration1: 1, WLANConfiguration2: 0, WLANConfiguration3: 1 });
  });

  it("finds the user name itself when none is set", async () => {
    userSetting = "";
    try {
      expect(await run("fritzbox.overview")).toContain("FRITZ!Box 7590 AX, FRITZ!OS");
    } finally {
      userSetting = USER;
    }
  });

  it("says when the password is wrong", async () => {
    password = "not-the-password";
    try {
      expect(await run("fritzbox.overview")).toContain(
        "The FRITZ!Box does not accept the user name and password",
      );
    } finally {
      password = PASSWORD;
    }
  });

  it("says why the box cannot be reached: an untrusted certificate, a closed port", async () => {
    try {
      addressSetting = tlsBox;
      const tls = await run("fritzbox.overview");
      expect(tls).toContain("self-signed certificate, and CustosHome does not trust it yet");
      expect(tls).toContain('"Check certificate"');
      expect(tls).toContain("DEPTH_ZERO_SELF_SIGNED_CERT");
      addressSetting = closedBox;
      const closed = await run("fritzbox.overview");
      expect(closed).toContain("The FRITZ!Box refuses the connection on this port.");
      expect(closed).toContain("ECONNREFUSED");
    } finally {
      addressSetting = "";
    }
  });

  it("never shows the password, Wi-Fi keys, the provider's sign-in or session ids", () => {
    const all = answers.join("\n");
    for (const secret of [PASSWORD, WIFI_KEY, PPP_USER, SID]) expect(all).not.toContain(secret);
  });
});
