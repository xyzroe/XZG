const disbl = "disabled";
const chck = "checked";
const classHide = "visually-hidden d-none"; // d-none removes layout; visually-hidden kept for pages not yet migrated
var hostName = "XZG"; // page title suffix, replaced by the Device ID once known
var ghMirror = ""; // GitHub mirror (General page, root data "ghMirror"), docs/GITHUB_MIRROR.md: "kkgithub.com" or "https://gh-proxy.com/"
// GitHub URL -> through the mirror, the rule of main/ghmirror.h ghm_url: a prefix ("https://...") goes in front of the whole URL;
// a domain D replaces the host: github.com -> D, api./codeload.github.com and raw./objects./release-assets./avatars.githubusercontent.com -> <sub>.D
const ghUrl = (u) => (ghMirror ? u.replace(/^https:\/\/(?:(api|codeload)\.)?github\.com(?=[/?]|$)|^https:\/\/(raw|objects|release-assets|avatars)\.githubusercontent\.com(?=[/?]|$)/, (m, a, b) => ghMirror.startsWith("https://") ? ghMirror + m : "https://" + (a || b ? (a || b) + "." : "") + ghMirror) : u);
// Empty = same origin. For the gulp dev server set localStorage.xzgDeviceIp = "http://<device-ip>"
const deviceIp = localStorage.getItem("xzgDeviceIp") || "";
const apiLink = deviceIp + "/api?action=";
const spiner = $("<span>", {
  role: "status",
  class: "spinner spinner-border spinner-color spinner-border-sm",
}).css("margin-left", "10px");
const spiner2 = $("<span>", {
  class: classHide,
});

const statusOk = $("<span>", {
  role: "status",
})
  .css("margin-left", "10px")
  .text("✅");

const statusFail = $("<span>", {
  role: "status",
})
  .css("margin-left", "10px")
  .text("❌");

const zbFwInfoUrl = "https://raw.githubusercontent.com/xyzroe/XZG/zb_fws/ti/manifest.json";

const headerText = "#modal .modal-title";
const headerBtnClose = "#modal .modal-btn-close";
const modalBody = "#modal .modal-body";
const modalBtns = "#modal .modal-footer";

const pages = {
  API_PAGE_ROOT: { num: 0, str: "/", file: "root.html.gz" },
  API_PAGE_GENERAL: { num: 1, str: "/general", file: "general.html.gz" },
  API_PAGE_NETWORK: { num: 2, str: "/network", file: "network.html.gz" },
  API_PAGE_UARTS: { num: 3, str: "/uarts", file: "uarts.html.gz" },
  API_PAGE_SECURITY: { num: 4, str: "/security", file: "security.html.gz" },
  API_PAGE_TOOLS: { num: 5, str: "/tools", file: "tools.html.gz" },
  API_PAGE_ABOUT: { num: 6, str: "/about", file: "about.html.gz" },
  API_PAGE_MQTT: { num: 7, str: "/mqtt", file: "mqtt.html.gz" },
  API_PAGE_VPN: { num: 8, str: "/vpn", file: "vpn.html.gz" },
  API_PAGE_HARDWARE: { num: 9, str: "/hardware", file: "hardware.html.gz" },
  API_PAGE_LOGS: { num: 10, str: "/logs", file: "logs.html.gz" },
  API_PAGE_BLE: { num: 12, str: "/ble", file: "ble.html.gz" }, // Bluetooth, parser data via /api/ble/* (ble.js)
  API_PAGE_DEBUG: { num: 5, str: "/debug", file: "debug.html.gz" },
  API_PAGE_ZIGBEE: { num: 13, str: "/zigbee", file: "zigbee.html.gz" }, // local coordinator, data via /api/zigbee/* (zigbee.js)
  API_PAGE_IR: { num: 14, str: "/ir", file: "ir.html.gz" }, // infrared, data via /api/ir/* (ir.js)
  API_PAGE_AUTOMATION: { num: 15, str: "/automation", file: "automation.html.gz" }, // automations, data via /api/automation* (automation.js), no page JSON
};

const commands = {
  CMD_ZB_ROUTER_RECON: 0,
  CMD_ZB_RST: 1,
  CMD_ZB_BSL: 2,
  CMD_ESP_RES: 3,
  CMD_ADAP_LAN: 4,
  CMD_ADAP_USB: 5,
  CMD_LED_ACT: 6,
  CMD_ZB_FLASH: 7,
  CMD_ESP_UPD_URL: 9,
  CMD_ZB_CHK_FW: 10,
  CMD_ZB_CHK_HW: 11,
  CMD_ZB_LED_TOG: 12,
  CMD_ESP_FAC_RES: 13,
  CMD_ZB_ERASE_NVRAM: 14,
  CMD_DNS_CHECK: 15,
  CMD_BRD_NAME: 16,
  CMD_HW_DETECT: 17,
  CMD_UART_BAUD: 18,
  CMD_UART_ROLE: 19,
  CMD_UART_PIN: 20,
};

const api = {
  actions: {
    API_GET_PAGE: 0,
    API_GET_PARAM: 1,
    API_STARTWIFISCAN: 2,
    API_WIFISCANSTATUS: 3,
    API_WIFICONNECTSTAT: 7,
    API_CMD: 8,
  },
  pages: pages,
  commands: commands,
};

// login.html loads this file too: no page loading, SSE or API polling there (every request would be a 401)
const onLogin = !!document.getElementById("loginForm");
const apiParamUrl = apiLink + api.actions.API_GET_PARAM + "&param=";
const apiCmdUrl = apiLink + api.actions.API_CMD + "&cmd=";

const IconsStatusCodes = {
  OK: 1,
  WARN: 2,
  ERROR: 3,
};

let updateValues = {};

const TAB_ICON = { "/uarts": "activity", "/network": "ethernet", "/vpn": "vpn", "/mqtt": "mqtt", "/general": "gear", "/hardware": "cpu", "/zigbee": "zigbee", "/tools": "systemControl", "/debug": "bug", "/logs": "terminal" };
// Menu groups: one menu entry (data-pages on the <li>) = several pages shown as tabs above the page
function navSetActive(url) {
  $("#menu .nav-active").removeClass("nav-active");
  let pages = null;
  $("#menu li[data-pages]").each(function () {
    const list = this.dataset.pages.split(",");
    if (list.includes(url)) {
      $(this).addClass("nav-active");
      pages = list;
    }
  });
  const $t = $("#pageTabs").empty();
  if (pages && pages.length > 1) {
    pages.forEach((u) => {
      $t.append(
        $('<li class="nav-item" role="presentation"></li>').append(
          $('<button type="button" class="nav-link"></button>')
            .toggleClass("active", u === url)
            .attr("data-href", u)
            .html('<svg class="card_icon" viewBox="0 0 16 16"><use xlink:href="/img/icons.svg#' + TAB_ICON[u] + '" /></svg> <span class="align-middle" data-i18n="' + PAGE_TITLE_KEY[u] + '"></span>')
        )
      );
    });
    $t.prop("hidden", false).find("[data-i18n]").each(function () {
      $(this).text(i18next.t($(this).attr("data-i18n")));
    });
    const act = $t.find(".nav-link.active")[0];
    if (act) act.scrollIntoView({ inline: "nearest", block: "nearest" });
  } else {
    $t.prop("hidden", true);
  }
  document.body.classList.toggle("has-tabs", !!(pages && pages.length > 1));
}

function handleResize() {
  const narrow = window.innerWidth <= 767;
  $(".ui_set").toggleClass("vstack", narrow).toggleClass("hstack", !narrow);
  $("#pageName").toggle(!narrow);
}

window.addEventListener("resize", handleResize);
document.addEventListener("scroll", function () {
  document.getElementById("credits").style.display = window.innerHeight + window.scrollY >= document.body.offsetHeight ? "block" : "none";
});

// Hints shown in the pin lists (ESP32); what a pin can do and who uses it is told by the firmware (main/pins.c)
const GPIO_NOTE = { 0: "strapping", 1: "console TX", 2: "strapping", 3: "console RX", 12: "strapping", 15: "strapping" };

// Hardware page: the firmware checks the values of the form (nothing is saved) and the lists show its answer:
// used = [[pin, element id, name]..], in = ids of pins that are only read, bad = [{id, pin, text, new}..]
let pinReq = 0;
function pinCheck() {
  const form = document.getElementById("hwCfg");
  if (!form || !gpiosReady) return;
  const req = ++pinReq;
  form.querySelectorAll(".gpio-select option:checked").forEach((o) => (o.disabled = false)); // a disabled one is not sent
  $.post("/saveParams", $(form).serialize() + "&check=1&pageId=" + api.pages.API_PAGE_HARDWARE.num, (r) => {
    if (req === pinReq && document.contains(form) && r && r.used) showPins(form, r);
  }, "json");
}

function showPins(form, r) {
  const inputOnly = chipInfo.inputOnly || [];
  form.querySelectorAll(".gpio-select").forEach((sel) => {
    const pinOf = (v) => (sel.id === "ethClk" ? v.split("_")[0] : v); // ethClk: pin part only
    Array.from(sel.options).forEach((o) => {
      if (o.value === "-1") return;
      const pin = +pinOf(o.value);
      const by = r.used.find((u) => u[0] === pin && u[1] !== sel.id);
      const noOut = inputOnly.includes(pin);
      const notes = [];
      if (noOut) notes.push("input only");
      if (chipInfo.target === "esp32" && GPIO_NOTE[pin]) notes.push(GPIO_NOTE[pin]);
      if (by) notes.push("used: " + by[2]);
      if (sel.id !== "ethClk") o.textContent = notes.length ? `${pin} — ${notes.join(", ")}` : `${pin}`;
      o.disabled = o.value !== sel.value && (!!by || (noOut && !r.in.includes(sel.id)));
    });
    const bad = r.bad.filter((b) => b.id === sel.id).map((b) => b.text);
    sel.classList.toggle("is-invalid", bad.length > 0);
    sel.title = bad.join("; ");
  });
  $("#pinBad").text(r.bad.map((b) => b.text).join("; "));
  $("form.saveParams button[type='submit']").prop(disbl, r.bad.some((b) => b.new)); // what the saved config has already may stay
}

function updateOptions() {
  disableEthPhy();
  toggleUartVisibility();
  initMasonry();
  pinCheck();
}

function toggleUartVisibility() {
  if (!document.getElementById("1uartBox")) return;
  [1, 2].forEach((n) => {
    const on = document.getElementById(n + "uartRx").value !== "-1" && document.getElementById(n + "uartTx").value !== "-1";
    document.getElementById(n + "uartBox").toggleAttribute("hidden", !on);
  });
}

function makeGPIOs() {
  const ethernetClkModes = ["0_IN", "0_OUT", "16_OUT", "17_OUT"];

  fetch(apiParamUrl + "chip").then((r) => r.json()).catch(() => ({})).then((chip) => {
    chipInfo = chip;
    const pins = chip.gpios || [];
    document.querySelectorAll(".gpio-select").forEach((select) => {
      select.innerHTML = "";
      const add = (value, text) => {
        const option = document.createElement("option");
        option.value = value;
        option.textContent = text;
        select.appendChild(option);
      };
      if (select.id !== "ethClk") add(-1, "None"); // the clock always has a mode
      (select.id === "ethClk" ? ethernetClkModes : pins).forEach((v) => add(v, `${v}`));
      select.addEventListener("change", updateOptions);
    });
    gpiosReady = true;
    if (hwForm) setFormValues(hwForm);
    updateOptions();
    const ethPhy = document.getElementById("ethPhy");
    if (ethPhy) ethPhy.addEventListener("change", updateOptions);
  });
}

document.addEventListener("DOMContentLoaded", function () {
  setTimeout(connectEvents, 300);
  i18nApply();
});

// Ethernet rows: PHY "None" hides everything, W5500 shows the SPI rows, other PHYs the EMAC rows. Chips without
// EMAC (chip.emac === false) offer no EMAC PHYs.
let chipInfo = {};
let gpiosReady = false;
let hwForm = null;
function disableEthPhy() {
  const ethPhy = document.getElementById("ethPhy");
  if (!ethPhy) return;
  const phy = ethPhy.value;
  const noEmac = chipInfo.emac === false;
  Array.from(ethPhy.options).forEach((o) => {
    o.hidden = o.disabled = noEmac && o.value !== "None" && o.value !== "W5500";
  });
  document.querySelectorAll(".eth-emac").forEach((r) => (r.style.display = phy === "None" || phy === "W5500" || noEmac ? "none" : ""));
  document.querySelectorAll(".eth-spi").forEach((r) => (r.style.display = phy === "W5500" ? "" : "none"));
  const pwr = document.getElementById("ethPwr").closest("tr");
  if (pwr) pwr.style.display = phy === "None" ? "none" : "";
}

function identifyLed(event, element, led) {
  event.preventDefault();

  const offLed = "💡";
  const onLed = "⭕";
  let count = 0;
  const blinkingText = element.nextElementSibling;

  blinkingText.textContent = i18next.t("p.to.ls");

  function toggleEmoji() {
    element.innerHTML = element.innerHTML === offLed ? onLed : offLed;
    count++;

    if (count < 11) {
      // Needed changes x 2 + 1
      setTimeout(toggleEmoji, 500);
    } else {
      element.innerHTML = offLed;
      blinkingText.textContent = "";
    }
  }

  $.get(apiCmdUrl + api.commands.CMD_LED_ACT + "&act=3&led=" + led, function (data) {
    blinkingText.textContent = i18next.t("p.to.lb");
    toggleEmoji();
  }).fail(function () {
    errToast(i18next.t("c.ercn"));
  });
}

$(document).ready(function () {
  //handle active nav
  loadPage(document.location.pathname);

  if (isMobile()) {
    if (!(localStorage.getItem("shv_sdnv_frst_t") == 1)) {
      //show sidenav first time
      $("#sidenav").addClass("sidenav-active");
      localStorage.setItem("shv_sdnv_frst_t", 1);
    }
    setupSwipeHandler();
    $("#pageContent,#pageTabsWrap").removeClass("container"); //no containers for mobile
  }

  handleResize();

  handleClicks();

  handleMsg();
});

function copyCode() {
  const textArea = $("#generatedFile");
  if (!navigator.clipboard) {
    textArea.focus();
    textArea.select();
    try {
      document.execCommand("copy");
    } catch (err) {
      console.error("copy:", err);
    }
  } else {
    navigator.clipboard.writeText(textArea.val()).catch((err) => console.error("copy:", err));
  }
  $("#clipIco").attr("xlink:href", "/img/icons.svg#clipboard2-check");
  setTimeout(() => $("#clipIco").attr("xlink:href", "/img/icons.svg#clipboard2"), 3000);
}

function generateConfig(params) {
  let result;
  const mist_cfg_txt = `baudrate: ${$("#baud").val()}
# ${i18next.t("p.zi.cfg.dzl")}
	disable_led: false
# ${i18next.t("p.zi.cfg.sopm")}
advanced:
	transmit_power: 20`;
  const ip = window.location.host;
  const port = $("#port").val();
  if (ip == "192.168.1.1") $("#apAlert").removeClass(classHide);
  switch (params) {
    case "zha":
      result = "socket://" + ip + ":" + port;
      break;
    case "z2m":
      result = `# ${i18next.t("p.zi.cfg.ss")}
serial:
# ${i18next.t("p.zi.cfg.lxzg")}
  port: tcp://${ip}:${port}
  ${mist_cfg_txt}`;
      break;
    case "usb":
      result = `# ${i18next.t("p.zi.cfg.ha")}
# ${i18next.t("p.zi.cfg.lin")}
# ${i18next.t("p.zi.cfg.ss")}
serial:
# ${i18next.t("p.zi.cfg.lxzg")}
  port: ${i18next.t("p.zi.cfg.dp")}
  ${mist_cfg_txt}`;
      break;

    default:
      break;
  }
  $("#generatedFile").val(result);
}

function loadPage(url) {
  if (onLogin) return;
  if (typeof dashStop === "function") dashStop();
  if (typeof zigbeeStop === "function") zigbeeStop(); // /zigbee timers (zigbee.js)
  if (typeof irStop === "function") irStop();
  if (typeof bleStop === "function") bleStop();
  if (typeof automationStop === "function") automationStop();
  delete updateValues.zbRole;

  if (window.location.pathname !== url) {
    window.history.pushState("", document.title, url);
  }
  navSetActive(url);



  document.body.classList.toggle("dash-full", url === api.pages.API_PAGE_ROOT.str); // dashboard: edge-to-edge

  const pageInit = {
    [api.pages.API_PAGE_GENERAL.str]: modulesInit,
    [api.pages.API_PAGE_BLE.str]: () => bleInit(),
    [api.pages.API_PAGE_IR.str]: () => irInit(),
    [api.pages.API_PAGE_AUTOMATION.str]: () => automationInit(),
    [api.pages.API_PAGE_ZIGBEE.str]: () => {
      if (typeof zigbeeInit === "function") zigbeeInit(); // loads its own data from /api/zigbee/*
    },
    [api.pages.API_PAGE_ROOT.str]: () => dashInit(),
    [api.pages.API_PAGE_NETWORK.str]: () => {
      if ($("#wifiSsid").val().length > 1) {
        setTimeout(() => $("#collapseWifiPass").collapse("show"), 500);
      }
    },
    [api.pages.API_PAGE_SECURITY.str]: () => {
      if ($("#webAuth").prop(chck)) SeqInputDsbl(false);
      if ($("#fwEnabled").prop(chck)) SeqInputDsblFw(false);
    },
    [api.pages.API_PAGE_TOOLS.str]: fwuInit,
    [api.pages.API_PAGE_DEBUG.str]: () => {
      partsPageInit();
      fbList(FB_ROOT);
    },
    [api.pages.API_PAGE_HARDWARE.str]: hardwarePageInit,
    [api.pages.API_PAGE_LOGS.str]: logStatRefresh,
  };
  const page = Object.values(api.pages).find((pg) => pg.str === url) || api.pages.API_PAGE_ROOT;
  apiGetPage(page, pageInit[page.str] && (() => pageInit[page.str]()));
  if (url != api.pages.API_PAGE_NETWORK.str && $(".toast").hasClass("show")) {
    if ($("#toastBody").text().indexOf("Wi-Fi mode") > 0) {
      $(".toast").toast("hide");
    }
  }
}

const PAGE_TITLE_KEY = {
  [api.pages.API_PAGE_ROOT.str]: "l.st",
  [api.pages.API_PAGE_GENERAL.str]: "l.ge",
  [api.pages.API_PAGE_NETWORK.str]: "l.ne",
  [api.pages.API_PAGE_UARTS.str]: "l.ua",
  [api.pages.API_PAGE_MQTT.str]: "l.mq",
  [api.pages.API_PAGE_VPN.str]: "l.vp",
  [api.pages.API_PAGE_BLE.str]: "l.bl",
  [api.pages.API_PAGE_IR.str]: "l.ir",
  [api.pages.API_PAGE_AUTOMATION.str]: "automation.title",
  [api.pages.API_PAGE_SECURITY.str]: "l.se",
  [api.pages.API_PAGE_TOOLS.str]: "p.to.sc",
  [api.pages.API_PAGE_DEBUG.str]: "p.to.dt",
  [api.pages.API_PAGE_ABOUT.str]: "l.ab",
  [api.pages.API_PAGE_HARDWARE.str]: "l.hw",
  [api.pages.API_PAGE_LOGS.str]: "l.lg",
  [api.pages.API_PAGE_ZIGBEE.str]: "l.zb",
};

function localizeTitle(url) {
  const page_title = PAGE_TITLE_KEY[url] ? i18next.t(PAGE_TITLE_KEY[url]) : "";
  $("[id='pageName']").text(page_title); //update page name
  $("title[id='pageName']").text(page_title + " - " + hostName); //update page title
}

function apiGetPage(page, doneCall, loader = true) {
  let animDuration = 0;
  const locCall = doneCall;
  if (loader) {
    animDuration = 200;
    showPreloader(true);
  }
  $("#pageContent")
    .fadeOut(animDuration)
    .load("/html/" + page.file, function (response, status, xhr) {
      if (status == "error") {
        console.log("page load:", xhr.status, xhr.statusText);
      } else {
        if (loader) {
          showPreloader(false);
        }
        if (xhr.getResponseHeader("Authentication") == "ok") $(".logoutLink").removeClass(classHide);
        $("#pageContent").fadeIn(animDuration);
        initMasonry();

        $("form.saveParams").on("submit", function (e) {
          e.preventDefault();
          if (this.id === "netCfg") {
            var ethEnblSw = document.getElementById("ethEnbl").checked;
            var wifiEnblSw = document.getElementById("wifiEnbl").checked;
            if (!ethEnblSw && !wifiEnblSw) {
              toastConstructor("anyNetEnbl");
              setTimeout(function () {
                $(".toast").toast("hide");
              }, 10000);
              return;
            }
          }

          if (this.id === "netCfg" && !net6FormOk(this)) return;
          const newNet = this.id === "zbCfgForm" ? zbNetAsk() : 0; // 1 = overwrite the Zigbee network of the radio
          if (newNet < 0) return;
          const btn = $("form.saveParams button[type='submit']");
          spiner.appendTo(btn);
          spiner2.appendTo(btn);
          btn.prop("disabled", true);
          if (this.id === "uartCfg") {
            const p1 = $("#uart1TcpPort").val();
            const p2 = $("#uart2TcpPort").val();
            const clash = p1 && p2 && p1 == p2;
            $("#uartAlert").toggleClass(classHide, !clash);
            if (clash) {
              btn.prop("disabled", false);
              spiner.remove();
              spiner2.remove();
              return;
            }
          }
          let data = $(this).serialize() + "&pageId=" + page.num; //add page num
          if (newNet) data += "&zbNewNet=1";
          $(this)
            .find("input[type=checkbox]:not(:checked)")
            .each(function () {
              if (this.name) data += "&" + encodeURIComponent(this.name) + "=off";
            });
          const restartPages = [api.pages.API_PAGE_GENERAL.num, api.pages.API_PAGE_HARDWARE.num, api.pages.API_PAGE_MQTT.num, api.pages.API_PAGE_VPN.num, api.pages.API_PAGE_BLE.num];
          $.ajax({
            type: "POST",
            url: e.currentTarget.action,
            data: data,
            success: function (resp) {
              dirtyReset(e.target);
              if (page.num === api.pages.API_PAGE_UARTS.num) radioAfterSave();
              if (restartPages.includes(page.num) || resp === "restart") {
                setTimeout(() => modalConstructor("restartWait"), 2000);
              } else {
                modalConstructor("saveOk");
              }
            },
            error: function (x) {
              const t = "p.zb.err." + (x && x.responseText); // texts of the Zigbee settings (uartBusy, badPanId ...)
              errToast(i18next.t("c.erss") + (page.num === api.pages.API_PAGE_ZIGBEE.num && i18next.exists(t) ? ": " + i18next.t(t) : ""));
            },
            complete: function () {
              spiner.remove();
              spiner2.remove();
              btn.prop("disabled", false);
            },
          });
        });
        $("button").click(function () {
          const jbtn = $(this);
          const cmd = jbtn.attr("data-cmd");
          if (cmd) {
            spiner.appendTo(jbtn);
            jbtn.prop("disabled", true);
            const cmdUart = jbtn.attr("data-uart"); // per-UART radio lines (UARTs page)
            const done = (mark, cls, msg, after) => {
              if (cmdUart) radioResult(cmdUart, cls, jbtn.text().trim() + ": " + msg);
              spiner.remove();
              jbtn.prop("disabled", false);
              mark.appendTo(jbtn);
              setTimeout(() => {
                mark.remove();
                if (after) after();
              }, 2000);
            };
            $.get(apiCmdUrl + cmd + (cmdUart ? "&uart=" + cmdUart : ""), function () {
              done(statusOk, "text-success", i18next.t("c.ok"), cmd == 3 && (() => modalConstructor("restartWait")));
            }).fail(function (x) {
              done(statusFail, "text-danger", x.status === 409 ? i18next.t("p.uart.rc.busy") : i18next.t("c.err"));
            });
          }
        });

        makeGPIOs();

        let selectedTimeZone = null;
        let zonesDone = false; // the zone list request finished (loaded or failed)
        // Select the saved zone once both the values and the zone list (or its failure) are in.
        // A zone missing from the list is added so saving cannot overwrite it with an empty value.
        const applyTimeZone = () => {
          if (!zonesDone || !selectedTimeZone) return;
          const $dropdown = $("#timeZoneId");
          if (!$dropdown.find("option").filter((_, o) => o.value == selectedTimeZone).length) {
            $dropdown.append(new Option(selectedTimeZone, selectedTimeZone));
          }
          $dropdown.val(selectedTimeZone);
        };

        if (page.str !== api.pages.API_PAGE_ZIGBEE.str && page.str !== api.pages.API_PAGE_AUTOMATION.str) fetch(apiLink + api.actions.API_GET_PAGE + "&page=" + page.num)
          .then((response) => {
            if (!response.ok) {
              throw new Error("Network response was not ok " + response.statusText);
            }
            return response.json(); // Предполагается, что данные в формате JSON
          })
          .then((data) => {
            const values = data;

            if ("timeZoneName" in values) {
              selectedTimeZone = values.timeZoneName;
              applyTimeZone();
            }
            [["hwLedUsbIs", "modeLedBtn"], ["hwLedPwrIs", "pwrLedBtn"]].forEach(([key, btn]) => {
              if (values[key]) {
                showDivById("ledsCard");
                showDivById(btn);
              }
            });
            dataReplace(values);
            if (page.num === api.pages.API_PAGE_BLE.num) blePage(values); // the mode decides what the page shows
            if (page.num !== api.pages.API_PAGE_ROOT.num) dataReplace(updateValues, true); // live stat cards (UARTs, MQTT)
            setTimeout(dirtyInit, 0); // unsaved-changes baseline after the fill
          })
          .catch((error) => {
            console.error("fetch:", error);
          });

        langSelInit();
        updateLocalizedContent();

        $("[title]").each(function () {
          setTitleAndActivateTooltip(this, $(this).attr("title"));
        });

        if ($("#timeZoneId").length) {
          fetch(apiParamUrl + "timeZones")
            .then((response) => {
              if (!response.ok) throw new Error("HTTP " + response.status);
              return response.json();
            })
            .then((zones) => {
              if (!Array.isArray(zones) || !zones.length) throw new Error("empty list");
              const $dropdown = $("#timeZoneId");
              $dropdown.empty();
              zones.forEach((item) => {
                $dropdown.append(new Option(item, item));
              });
              zonesDone = true;
              applyTimeZone();
            })
            .catch((error) => {
              console.error("zones:", error);
              zonesDone = true;
              applyTimeZone(); // values may arrive later; applyTimeZone runs again then
            });
        }

        if (typeof locCall == "function") locCall(); //callback
      }
    });
}

function showDivById(divId) {
  $("#" + divId).removeAttr("hidden");
  setTimeout(relayoutMasonry, 0);
}

function getReadableTime(ms) {
  const pad = (n) => (n < 10 ? "0" : "") + n;
  const total = Math.floor(ms / 1000);
  const seconds = total % 60;
  const minutes = Math.floor(total / 60) % 60;
  const hours = Math.floor(total / 3600) % 24;
  return `${Math.floor(total / 86400)} d ${pad(hours)}:${pad(minutes)}:${pad(seconds)}`;
}

function setTitleAndActivateTooltip(element, newTitle) {
  if (element) {
    element.setAttribute("data-bs-original-title", newTitle);
    const tooltipInstance = bootstrap.Tooltip.getInstance(element);
    if (tooltipInstance) {
      tooltipInstance.update();
    } else {
      new bootstrap.Tooltip(element, { placement: "bottom", boundary: "viewport" });
    }
  }
}

function showCardDrawIcon(property, values) {
  const card = { ethConn: "ttEt", apState: "ttAp", wifiMode: "ttWi" }[property];
  if (card) showDivById(card);
  // feature stat cards (MQTT, VPN): visible only while the feature is on
  const feat = { mqBroker: ["ttMq", (v) => !!v && v !== "-"], wgEn: ["ttVp", (v) => !!v] }[property];
  if (feat) {
    const el = document.getElementById(feat[0]);
    if (el && el.hidden === feat[1](values[property])) {
      el.hidden = !el.hidden;
      setTimeout(relayoutMasonry, 0);
    }
  }
}

// ---------- header status bar ----------
// Only services that are enabled in the settings (or present on the device) get an icon; the colour is the state:
// ok = working / connected, warn = enabled but not (yet) connected, err = failed, idle = running, nobody connected,
// busy = in progress (flashing, updating), info = something to look at (update available).
const sbT = (k, o) => i18next.t(k, o);
const SB_ITEMS = [
  { id: "eth", icon: "ethernet", href: "/network", on: (v) => v.ethEnbl, st: (v) => (v.ethConn ? "ok" : "err"),
    tip: (v) => [sbT("sb.eth"), v.ethConn ? sbT("c.conn") + " \u00b7 " + v.ethSpd + " Mbps" : sbT("c.disconn"), v.ethConn && v.ethIp] },
  { id: "wifi", icon: "wifi", href: "/network", on: (v) => v.wifiEnbl, st: (v) => (v.wifiConn == 1 ? "ok" : v.wifiConn == 2 ? "warn" : "err"),
    tip: (v) => [sbT("sb.wifi"), v.wifiConn == 1 ? sbT("c.conn") : v.wifiConn == 2 ? sbT("sb.wait") : sbT("c.disconn"), v.wifiConn == 1 && v.wifiSsid, v.wifiConn == 1 && v.wifiIp, v.wifiConn == 1 && v.wifiRssi] },
  { id: "ap", icon: "broadcast-pin", href: "/network", on: (v) => v.apState > 0, st: (v) => (v.apCli > 0 ? "ok" : "idle"),
    tip: (v) => [sbT("sb.ap"), v.apName, sbT("sb.cl", { n: v.apCli || 0 })] },
  { id: "mqtt", icon: "mqtt", href: "/mqtt", on: (v) => v.mqBroker && v.mqBroker !== "-", st: (v) => (v.mqConnect ? "ok" : "warn"),
    tip: (v) => [sbT("sb.mqtt"), v.mqConnect ? sbT("c.conn") : sbT("sb.wait"), v.mqBroker, v.mqConnect && "\u2191" + v.mqPublished + " \u2193" + v.mqReceived] },
  { id: "vpn", icon: "vpn", href: "/vpn", on: (v) => v.wgEn, st: (v) => (v.wgInit && v.wgConnect ? "ok" : "warn"),
    tip: (v) => [sbT("sb.vpn"), v.wgInit && v.wgConnect ? sbT("c.conn") : sbT("sb.wait"), v.wgRemoteAddr, v.wgDeviceAddr] },
  { id: "ble", icon: "bluetooth", href: "/ble", on: (v) => v.bleOn, st: (v) => ((v.bleRole === 2 ? v.bleDev : v.bleCln) > 0 ? "ok" : "idle"), // role 1 proxy, 2 parser
    tip: (v) => [sbT("sb.ble"), v.bleRole === 2 ? sbT("sb.on", { n: v.bleDev || 0 }) : sbT("sb.cl", { n: v.bleCln || 0 })] },
  { id: "zb", icon: "zigbee", href: "/zigbee", on: (v) => v.zbOn == 1, st: (v) => ({ up: "ok", starting: "busy", down: "warn" })[v.zbState] || "err",
    tip: (v) => [sbT("l.zb") + " \u00b7 " + sbT("p.zb.st.s." + (v.zbState || "error")), [{ zstack: "Z-Stack", ezsp: "EZSP" }[v.zbAdapter] || v.zbAdapter, v.zbLine === "tcp" ? v.zbHost : (v.zbLine || "").toUpperCase()].filter(Boolean).join(" \u00b7 "),
      v.zbCh && sbT("p.zb.st.ch", { c: v.zbCh, p: v.zbPan || "-" }), v.zbDev !== undefined && sbT("p.zb.st.devs") + ": " + v.zbDev, v.zbJoin > 0 && sbT("p.zb.pj.left", { n: v.zbJoin })] },
  { id: "ir", icon: "ir-remote", href: "/ir", on: (v) => v.ir && (v.ir.tx || v.ir.rx), st: (v) => ({ learning: "busy", sending: "busy", error: "warn" })[v.ir.state] || "ok", // v.ir: SSE ir_status (ir.js)
    tip: (v) => [sbT("p.ir.st.t"), sbT("p.ir.s." + v.ir.state), v.ir.state === "error" && sbT("p.ir.err." + v.ir.err)] },
  { id: "u1", icon: "activity", sub: "1", href: "/uarts", on: (v) => v.u1cln !== undefined && !(v.zbOn && v.zbLine === "uart1"), st: (v) => (v.flashMode ? "busy" : v.u1cln > 0 ? "ok" : "idle"),
    tip: (v) => [sbT("sb.u", { n: 1 }), v.flashMode ? sbT("sb.flash") : sbT("sb.cl", { n: v.u1cln }), "\u2191" + v.u1tx + " kB \u2193" + v.u1rx + " kB"] },
  { id: "u2", icon: "activity", sub: "2", href: "/uarts", on: (v) => v.u2cln !== undefined && !(v.zbOn && v.zbLine === "uart2"), st: (v) => (v.flashMode ? "busy" : v.u2cln > 0 ? "ok" : "idle"),
    tip: (v) => [sbT("sb.u", { n: 2 }), v.flashMode ? sbT("sb.flash") : sbT("sb.cl", { n: v.u2cln }), "\u2191" + v.u2tx + " kB \u2193" + v.u2rx + " kB"] },
  { id: "log", icon: "terminal", href: "/logs", on: (v) => v.logOn > 0, st: (v) => (v.logBad ? "err" : "ok"),
    tip: (v) => [sbT("sb.log"), sbT("sb.sinks", { on: v.logOn, bad: v.logBad })] },
  { id: "upd", icon: "cloud-download", href: "/tools",
    on: (v) => v.updAvail || /^downloading/.test(v.updState) || v.fsStale,
    st: (v) => (/^downloading/.test(v.updState) ? "busy" : "info"),
    tip: (v) => [/^downloading/.test(v.updState) ? sbT("sb.updp") + " " + v.updProgress + "%" : v.updAvail ? sbT("sb.upd") : sbT("sb.fs"), v.updAvail && v.updLatest] },
  { id: "sys", icon: "cpu", href: "/", on: (v) => sbSysBad(v) > 0, st: (v) => (sbSysBad(v) > 1 ? "err" : "warn"),
    tip: (v) => [sbT("sb.sys"), v.deviceTemp + " \u00b0C", sbT("sb.heap") + " " + v.espHeapUsed + "/" + v.espHeapSize + " kB"].concat(v.espPsramHeapSize > 0 ? ["PSRAM " + v.espPsramHeapUsed + "/" + v.espPsramHeapSize + " kB"] : []) },
];
// ---- #363 Modules: side menu and "disabled" notice by the saved state (root status), Settings > General > Modules ----
// undefined = not in this build (zbOn: no CONFIG_XZG_ZIGBEE, auEnbl: no automations) -> hidden; IR: an IR pin assigned
const MOD_ON = { zb: (v) => v.zbOn == 1, ble: (v) => v.bleRole > 0, ir: (v) => !!v.irHw, au: (v) => v.auEnbl === true };
const MOD_PAGE = { "/zigbee": "zb", "/ble": "ble", "/ir": "ir", "/automation": "au" };
function modNav(v) {
  if (!v || v.uptime === undefined) return; // no root status yet: keep the menu as it is
  $("#menu li[data-mod]").each((i, li) => void (li.hidden = !MOD_ON[li.dataset.mod](v)));
  const m = MOD_PAGE[location.pathname], off = m && !MOD_ON[m](v);
  let n = document.getElementById("modOff");
  if (!off) return n && n.remove();
  if (n) return;
  n = $('<div id="modOff" class="alert alert-info d-flex flex-wrap align-items-center gap-2"><span></span> <a class="alert-link"></a></div>');
  n.find("a").attr("href", m === "ir" ? "/hardware" : "/general"); // IR is on when a pin is assigned (Hardware page)
  n.find("span").text(i18next.t(m === "zb" && v.zbOn === undefined ? "p.zb.err.unsupported" : m === "ir" ? "p.ge.mod.irH" : "p.ge.mod.off"));
  n.find("a").text(i18next.t(m === "ir" ? "p.ir.hw" : "p.ge.mod.go"));
  $("#pageContent").prepend(n);
}

// the Modules card: BLE mode (BLE save, reboots), Zigbee coordinator line (Zigbee save), automations engine (live)
// Zigbee: 0 off, 1|2 = that UART in local mode (radio type = the UART role, CMD_UART_ROLE), 3 = remote radio over TCP.
// The firmware (zigbee_api.c cfg_patch) switches the chosen UART to local, the previous local UART back to network
// mode (its other settings stay) and clears zbUrl unless the line is TCP: the same as the UARTs page.
const MOD = {};
const modUartName = (n) => i18next.t("p.uart.u" + n);
async function modulesInit() {
  if (!document.getElementById("modCard")) return;
  const j = (u) => fetch(u, { cache: "no-store" }).then((r) => (r.ok ? r.json() : null)).catch(() => null);
  const page = (n) => j(apiLink + api.actions.API_GET_PAGE + "&page=" + n);
  const [root, ble, zb, ua, hw] = await Promise.all([j(apiParamUrl + "root"), page(api.pages.API_PAGE_BLE.num), j("/api/zigbee/settings"), page(api.pages.API_PAGE_UARTS.num), page(api.pages.API_PAGE_HARDWARE.num)]);
  const v = Object.assign({}, updateValues, root || {});
  const u = ua || {}, h = hw || {};
  const U = {};
  [1, 2].forEach((n) => {
    const pin = (k) => (h[n + "uart" + k] !== undefined && +h[n + "uart" + k] >= 0 ? k.toUpperCase() + " " + h[n + "uart" + k] : "");
    U[n] = { on: !!u["uart" + n + "On"], mode: +u["uart" + n + "Mode"] || 0, role: +u["uart" + n + "Role"] || 0, pins: [pin("Rx"), pin("Tx")].filter(Boolean).join(", ") };
  });
  Object.assign(MOD, { v, zb: zb || {}, U, local: !!u.zbAvail });
  if (ble && !ble.bleParse) $("#modBle option[value='2']").remove();
  $("#modBle").val(String(+(ble ? ble.bleRole : v.bleRole) || 0));
  const line = +MOD.zb.zbPort || 0;
  $("#modZbRow").prop("hidden", v.zbOn === undefined || !zb);
  [1, 2].forEach((n) => {
    const show = (MOD.local && U[n].on) || line === n; // a UART without pins (or no local mode in this build) is not offered
    $("#modZb option[value='" + n + "']").prop("hidden", !show).prop("disabled", !show).text(modUartName(n)); // pins go to the hint (#modZbH): a long label is cut at 360px
  });
  $("#modZb").val(String(line));
  $("#modZbUrl").val(MOD.zb.zbUrl || "");
  MOD.zbSel = null;
  modZbAdFill(String(line));
  $("#modAuRow").prop("hidden", v.auEnbl === undefined);
  $("#modAu").prop("checked", !!v.auEnbl);
  $("#modIr").text(i18next.t(v.irHw ? "c.en" : "c.dis"));
  MOD.base = modState();
  modDep();
  $("#modCard").off(".mod").on("input.mod change.mod", "select,input", modDep);
  $("#modSave").off("click").on("click", modSave);
  relayoutMasonry();
}
// radio type: a UART takes its role (Z-Stack / EZSP / ZBOSS = role 1..3 = zbAdapter 0..2), TCP takes zbAdapter (all five)
function modZbAdFill(sel) {
  if (MOD.zbSel === sel) return;
  MOD.zbSel = sel;
  const uart = sel === "1" || sel === "2";
  $("#modZbAd .mod-tcp").prop({ hidden: uart, disabled: uart });
  if (uart) $("#modZbAd").val(String(Math.max(0, MOD.U[sel].role - 1)));
  else $("#modZbAd").val(String(+MOD.zb.zbAdapter || 0));
}
const modState = () => ({ ble: $("#modBle").val(), zb: $("#modZb").val(), url: $("#modZbUrl").val().trim(), ad: $("#modZbAd").val(), au: $("#modAu").prop("checked") });
function modDep() {
  modZbAdFill($("#modZb").val());
  const s = modState(), b = MOD.base || s, U = MOD.U || {};
  $("#modBleH").text(i18next.t("p.ble.roleH." + s.ble));
  bleZbMod(MOD.v, +s.ble, +s.zb); // #371 (ble.js); Zigbee "0" when not in this build
  const uart = s.zb === "1" || s.zb === "2", tcp = s.zb === "3", line = +((MOD.zb || {}).zbPort || 0);
  $("#modZbTcp").prop("hidden", !tcp);
  $("#modZbAdBox").prop("hidden", s.zb === "0");
  const urlOk = !tcp || /^tcp:\/\/[^\s/]+:\d+$/.test(s.url);
  $("#modZbUrl").toggleClass("is-invalid", !urlOk);
  const h = [i18next.t(uart ? "p.ge.mod.zbLoc" : tcp ? "p.ge.mod.zbH" : "p.ge.mod.zbH0", { u: uart ? modUartName(s.zb) + (U[s.zb].pins ? " (" + U[s.zb].pins + ")" : "") : "" })];
  if (uart && U[s.zb].mode === 1 && line !== +s.zb) h.push(i18next.t("p.ge.mod.zbUsb", { u: modUartName(s.zb) }));
  if ((line === 1 || line === 2) && line !== +s.zb) h.push(i18next.t("p.ge.mod.zbBack", { u: modUartName(line) }));
  $("#modZbH").text(h.join(" "));
  const zbCh = s.zb !== b.zb || (s.zb !== "0" && s.ad !== b.ad) || (tcp && s.url !== b.url) || (uart && U[s.zb].role !== +s.ad + 1);
  MOD.ch = { ble: s.ble !== b.ble, zb: zbCh, au: s.au !== b.au };
  $("#modSave").prop("disabled", !urlOk || !Object.values(MOD.ch).some(Boolean));
}
async function modSave() {
  const s = modState(), c = MOD.ch || {}, btn = $("#modSave").prop("disabled", true);
  const post = (data) => $.post("/saveParams", data);
  let restart = false, reboot = false;
  try {
    if (c.au) {
      const r = await fetch("/api/automation/cfg", { method: "POST", headers: { "Content-Type": "application/json", "X-XZG": "1" }, body: JSON.stringify({ on: s.au }) });
      if (!r.ok) throw { responseText: "" };
    }
    if (c.zb) {
      const line = +s.zb, old = +MOD.zb.zbPort || 0, uart = line === 1 || line === 2;
      const role = uart && MOD.U[line].role !== +s.ad + 1; // the radio type of a UART is its role (Hardware page, same command)
      if (role) await $.get(apiCmdUrl + api.commands.CMD_UART_ROLE + "&uart=" + line + "&role=" + (+s.ad + 1));
      if (line !== old || line === 3) {
        const r = await post($.param(line === 3 ? { zbPort: 3, zbUrl: s.url, zbAdapter: s.ad } : { zbPort: line }) + "&pageId=" + api.pages.API_PAGE_ZIGBEE.num);
        restart = restart || r === "restart";
      } else if (role) reboot = true; // same UART, another radio: the coordinator picks the adapter at start
    }
    if (c.ble) {
      await post("bleRole=" + s.ble + "&pageId=" + api.pages.API_PAGE_BLE.num);
      restart = true; // the BLE memory is reserved at boot
    }
    if (reboot && !restart) {
      await $.get(apiCmdUrl + api.commands.CMD_ESP_RES);
      restart = true;
    }
    if (restart) setTimeout(() => modalConstructor("restartWait"), 2000);
    else modalConstructor("saveOk");
    modulesInit();
  } catch (x) {
    const t = "p.zb.err." + ((x && x.responseText) || "");
    errToast(i18next.t("c.erss") + (c.zb && i18next.exists(t) ? ": " + i18next.t(t) : x && x.responseText ? ": " + x.responseText : ""));
    modDep();
  }
}

function uartCardsLayout() {
  const n = $(".radio-card:not([hidden])").length; // one enabled UART: its card takes the full width
  $(".radio-card").toggleClass("col-md-6", n > 1).toggleClass("col-12", n <= 1);
  relayoutMasonry();
}
function sbSysBad(v) {
  const t = parseFloat(v.deviceTemp), h = v.espHeapSize ? v.espHeapUsed / v.espHeapSize : 0;
  return (t >= 80 ? 2 : t >= 70 ? 1 : 0) + (h >= 0.95 ? 2 : h >= 0.9 ? 1 : 0);
}
function sbRender(v) {
  const bar = document.getElementById("statusBar");
  if (!bar || !v || v.uptime === undefined) return;
  SB_ITEMS.forEach((it) => {
    let el = document.getElementById("sb-" + it.id);
    if (!el) {
      el = document.createElement("span");
      el.id = "sb-" + it.id;
      el.className = "sb-i";
      el.dataset.bsToggle = "tooltip";
      el.dataset.bsHtml = "true";
      el.hidden = true;
      el.innerHTML = '<svg viewBox="0 0 16 16"><use xlink:href="/img/icons.svg#' + it.icon + '"></use></svg>' + (it.sub ? "<b>" + it.sub + "</b>" : "");
      el.addEventListener("click", () => loadPage(it.href));
      bar.appendChild(el);
    }
    const on = !!it.on(v);
    el.hidden = !on;
    if (it.sub) el.querySelector("b").hidden = !(v.u1cln !== undefined && v.u2cln !== undefined); // a single UART needs no number
    if (!on) return;
    el.dataset.s = it.st(v);
    const lines = it.tip(v).filter((x) => x !== undefined && x !== false && x !== "" && x !== null);
    setTitleAndActivateTooltip(el, "<b>" + lines[0] + "</b>" + lines.slice(1).map((l) => "<br><i>" + l + "</i>").join(""));
  });
}

function updateTooltips() {
  const u = updateValues;
  sbRender(u);
  modNav(u);
  const valueToSet = i18next.t("p.st.dic.du") + "<br><i>" + getReadableTime(u.uptime) + "</i>";
  setTitleAndActivateTooltip(document.getElementById("clock"), "<b>" + valueToSet + "</b>");
}

function extractTime(dateStr) {
  const date = new Date(dateStr);
  let hours = date.getHours().toString();
  let minutes = date.getMinutes().toString().padStart(2, "0");
  let seconds = date.getSeconds().toString().padStart(2, "0");

  let pm = "AM";
  if (localStorage.getItem("clock_format_12h") == "true") {
    if (hours >= 12) {
      pm = "PM";
    }
    if (hours > 12) {
      hours = hours - 12;
    }
    if (hours == 0) {
      hours = 12;
      pm = "AM";
    }
    return `${hours}:${minutes}:${seconds} ${pm}`;
  } else {
    hours = hours.padStart(2, "0");
    return `${hours}:${minutes}:${seconds}`;
  }
}

// Ethernet PHY / clock-mode enums from the firmware (DP83848/RTL8201 have never been mapped here)
const PHY_NAMES = { 0: "LAN8720", 1: "TLK110", 3: "IP101" };
const CLK_MODES = { 0: "0_IN", 1: "0_OUT", 2: "16_OUT", 3: "17_OUT" };

// RFC 5952 compression: lowercase hex, longest run of zero groups replaced with "::".
function compressIPv6(addr) {
  if (typeof addr !== "string" || !addr.includes(":")) return addr;
  const parts = addr.split(":");
  if (parts.length !== 8) return addr;
  const groups = parts.map((g) => parseInt(g, 16));
  if (groups.some((g) => Number.isNaN(g))) return addr;
  let bestS = -1, bestL = 0, curS = -1, curL = 0;
  for (let i = 0; i < 8; i++) {
    if (groups[i] === 0) {
      if (curS < 0) { curS = i; curL = 1; } else { curL++; }
      if (curL > bestL) { bestL = curL; bestS = curS; }
    } else { curS = -1; curL = 0; }
  }
  const hex = groups.map((g) => g.toString(16));
  if (bestL < 2) return hex.join(":");
  return hex.slice(0, bestS).join(":") + "::" + hex.slice(bestS + bestL).join(":");
}

function dataReplace(values, navOnly = false) {
  if (values && values.ip6 && typeof values.ip6 === "object") net6Render(values.ip6);
  if (typeof dashFeed === "function") dashFeed(values); // main page dashboard (dash.js)
  var clockButton = document.getElementById("clock");
  if (clockButton) {
    clockButton.textContent = extractTime(values.localTime);
  }

  for (const property in values) {
    showCardDrawIcon(property, values);
    let $elements = navOnly ? $("nav.navbar [id='" + property + "'], .live-stats [id='" + property + "']") : $("[id='" + property + "']");
    if (property == "zbRole") {
      const roleCls = { 1: ".zfs_coordinator", 2: ".zfs_router", 3: ".zfs_thread" }[values[property]];
      if (roleCls) document.querySelectorAll(roleCls).forEach((card) => card.classList.add("selected"));
    }
    if (property == "ghMirror") {
      $("#ghMirrorPx").prop(chck, (ghMirror = values[property] || "").startsWith("https://"));
    }
    if (property == "deviceId" && values[property]) {
      hostName = values[property];
    }
    if (property === "uart1On" || property === "uart2On") {
      $("#uart" + property[4] + "TcpPort").prop(disbl, !values[property]); // UART not configured -> no port
      $("#radioCard" + property[4]).prop("hidden", !values[property]); // radio card only for an enabled UART
      setTimeout(uartCardsLayout, 0);
    }
    if (/^uart[12]Mode$/.test(property)) $("#uart" + property[4] + "TcpPort").prop(disbl, values[property] != 0); // USB bridge / Zigbee: no TCP socket
    if (property === "zbAvail") $("option.zb-port").prop("hidden", false);
    if (/^uart[12]Baud$/.test(property) && !$("#" + property + " option[value='" + values[property] + "']").length) {
      $("#" + property).append(new Option(values[property], values[property])); // non-standard baud still shown
    }
    if (property === "uart1Role" || property === "uart2Role") {
      const n = parseInt(property[4], 10); // page data arrives after the page callback
      radioSavedRole[n] = parseInt(values[property], 10) || 0;
      radioLast[n] = null;
      radioApplyRole(n, radioSavedRole[n]);
      pinLoad(n);
      $("#uart" + n + "Mode option[value='2']").prop("disabled", radioSavedRole[n] === 0); // local Zigbee needs a radio role (Hardware page)
    }
    if (/^u[12](rst|bsl)Lvl$/.test(property) || /^u[12]pinBusy$/.test(property)) {
      pinLive(property, values[property]); // SSE root_update, ~1 s
    }
    if (property == "updAvail" || property == "updLatest" || property == "fsStale") updNoticeSet(property, values[property]); // device card on tools
    if (property == "ethIPv6") showDivById("ethIPv6Row");
    if (property == "wifiIPv6" && values[property] != "noConn") showDivById("wifiIPv6Row");
    if (property == "u2cln") showDivById("u2box"); // second UART bridge exists
    if ((property == "espUpdAvail" || property == "rcpUpdAvail") && values[property] == 1) toastConstructor(property);
    if (property == "zbFwSaved" && values[property] == 1) $('td[id="zigbeeFwRev"]').addClass("fst-italic");
    if (property == "boardArray") modalConstructor("multiCfg", values[property]);
    if (property == "no_eth" && values[property] == 1) $("#ethCfg").hide();
    $elements.map(function () {
      const elemType = $(this).prop("nodeName").toLowerCase();
      let valueToSet = values[property];

      const isIpValue = /^(?:[0-9]{1,3}\.){3}[0-9]{1,3}$/.test(valueToSet);
      let asHtml = isIpValue && !property.toLowerCase().includes("mask");

      if (asHtml) {
        valueToSet = '<a href="http://' + valueToSet + '">' + valueToSet + "</a>";
      }

      switch (property) {
        case "connectedSocketStatus": //clients
          valueToSet = valueToSet ? i18next.t("p.st.zbc.sccy", { count: valueToSet }) : i18next.t("p.st.zbc.sccn");
          break;
        case "espCpu":
          updateProgressBar("prgCpu", valueToSet, 0, 100);
          break;
        case "espHeapSize": {
          updateProgressBar("prgHeap", values.espHeapUsed, 1, valueToSet);
          const hc = document.getElementById("espHeapUsed")?.closest("td");
          if (hc) hc.title = i18next.t("p.st.dic.hmin") + ": " + values.espHeapMin + " " + i18next.t("p.st.dic.kb") + ", " + i18next.t("p.st.dic.hblk") + ": " + values.espHeapBlock + " " + i18next.t("p.st.dic.kb");
          break;
        }
        case "espPsramHeapSize": {
          // 0 = no PSRAM mapped as heap: hide both the PSRAM row and the combined row
          const has = valueToSet > 0;
          document.getElementById("espPsramHeapRow")?.toggleAttribute("hidden", !has);
          document.getElementById("espHeapAllRow")?.toggleAttribute("hidden", !has);
          if (has) {
            updateProgressBar("prgPsramHeap", values.espPsramHeapUsed, 0, valueToSet);
            const pc = document.getElementById("espPsramHeapCell");
            if (pc) pc.title = i18next.t("p.st.dic.hmin") + ": " + values.espPsramHeapMin + " " + i18next.t("p.st.dic.kb") + ", " + i18next.t("p.st.dic.hblk") + ": " + values.espPsramHeapBlock + " " + i18next.t("p.st.dic.kb");
          }
          break;
        }
        case "espHeapAllSize":
          updateProgressBar("prgHeapAll", values.espHeapAllUsed, 0, valueToSet);
          break;
        case "espNvsSize":
          updateProgressBar("prgNvs", values.espNvsUsed, 0, valueToSet);
          break;
        case "espFsSize":
          updateProgressBar("prgFs", values.espFsUsed, 0, valueToSet);
          break;
        case "deviceTemp":
          updateProgressBar("prgTemp", valueToSet, 15, 100);
          break;
        case "1wTemp":
          $("#1wBar").removeAttr("hidden");
          updateProgressBar("prgTemp1w", valueToSet, 0, 100);
          break;
        case "wifiTxp": // 0.25 dBm units, -1 = Wi-Fi off
          valueToSet = valueToSet < 0 ? "-" : valueToSet / 4 + " dBm";
          break;
        case "wifiRssi":
          updateProgressBar("prgRssi", valueToSet, -105, 0);
          valueToSet = valueToSet + " dBm";
          break;
        case "connectedSocket": // socket time
          valueToSet = getReadableTime(values.uptime - valueToSet);
          break;
        case "mqConnectTime": // uptime (ms) of the MQTT connect, 0 = offline
        case "u1time":
        case "u2time": // uptime (ms) at which the first client connected, 0 = nobody
          valueToSet = valueToSet > 0 ? getReadableTime(values.uptime - valueToSet) : "-";
          break;
        case "uptime": // device uptime
          valueToSet = getReadableTime(valueToSet);
          break;
        case "ethSpd":
          if (valueToSet != "noConn") valueToSet = valueToSet + " Mbps";
          break;
        case "phyType":
          valueToSet = PHY_NAMES[valueToSet] ?? valueToSet;
          break;
        case "clkMode":
          valueToSet = CLK_MODES[valueToSet] ?? valueToSet;
          break;
        case "espPsram":
          updateValues[property] = values[property];
          {
            const psr = document.getElementById("espPsramRow");
            if (psr) psr.hidden = false;
            const pkg = values.espPsramPkg || 0;
            valueToSet = !valueToSet ? i18next.t("p.st.dic.nops") : pkg > valueToSet ? i18next.t("p.st.dic.psrc", { c: pkg, u: valueToSet }) : valueToSet + " " + i18next.t("p.st.dic.mb");
            const pt = document.getElementById("espPsramType");
            if (pt && !values.espPsram) pt.textContent = "";
          }
          break;
        case "espFlashType":
        case "espPsramType":
          updateValues[property] = values[property];
          valueToSet = { 1: i18next.t("p.st.dic.efti"), 2: i18next.t("p.st.dic.efte") }[valueToSet] ?? valueToSet;
          break;
        case "operationalMode":
          updateValues[property] = values[property];
          valueToSet = { 0: i18next.t("p.st.zbc.opn"), 1: i18next.t("p.st.zbc.opu") }[valueToSet] ?? valueToSet;
          break;
        case "zbRole":
          updateValues[property] = values[property];
          valueToSet = { 1: i18next.t("p.st.zr.c"), 2: i18next.t("p.st.zr.r") }[valueToSet] ?? valueToSet;
          break;
        case "ethDhcp":
        case "wifiDhcp":
          valueToSet = i18next.t(valueToSet ? "c.en" : "c.dis");
          break;
        case "ethConn":
        case "wifiConn":
        case "mqConnect":
        case "wgConnect":
          valueToSet = i18next.t(valueToSet ? "c.conn" : "c.disconn");
          break;
        case "apState":
          valueToSet = i18next.t(valueToSet == 2 ? "p.ne.apBr" : "p.ne.apOn");
          break;
        case "wifiMode":
          valueToSet = { 0: i18next.t("c.err"), 1: i18next.t("p.st.wc.mcl"), 2: i18next.t("p.st.wc.map") }[valueToSet] ?? valueToSet;
          break;
        case "wgInit":
          valueToSet = i18next.t(valueToSet ? "c.ok" : "c.err");
          break;
        case "ethIPv6":
        case "wifiIPv6":
          {
            // RFC 5952 compressed form; link like IPv4 only when globally routable
            const compressed = compressIPv6(valueToSet);
            $(this).attr("title", compressed);
            if (compressed !== "::" && !/^fe[89ab]/i.test(compressed)) { // global or ULA: clickable
              valueToSet = '<a href="http://[' + compressed + ']">' + compressed + "</a>";
              asHtml = true;
            } else {
              valueToSet = compressed;
            }
          }
          break;
      }

      if (valueToSet == "noConn") {
        valueToSet = i18next.t("c.nc");
      }

      switch (elemType) {
        case "input":
        case "textarea":
          const type = $(this).prop("type").toLowerCase();
          if (elemType == "input" && (type == "checkbox" || type == "radio")) {
            $(this).prop(chck, values[property]);
          } else {
            $(this).val(values[property]);
          }
          break;
        case "select":
          const selectElement = $(this);
          selectElement.find("option").each(function () {
            $(this).prop("selected", $(this).val() == valueToSet);
          });
          break;
        case "option":
          $(this).prop("selected", true);
          break;
        default:
          asHtml ? $(this).html(valueToSet) : $(this).text(valueToSet);
          break;
      }
    });
  }
  if (!navOnly) applyDeps();
}

function tglPassView(button) {
  const passwordInput = button.previousElementSibling;
  const show = passwordInput.type === "password";
  passwordInput.type = show ? "text" : "password";
  button.querySelector("svg use").setAttribute("xlink:href", "/img/icons.svg#" + (show ? "eye-slash-fill" : "eye-fill"));
}

function showPreloader(state) {
  $("#xzgPreloader").toggleClass(classHide, !state);
}

// Toast definitions: header/body i18n keys + buttons [class, text, click]
const _aHideToast = () => $(".toast").toast("hide");
const _aToastClose = ["btn btn-outline-primary", () => i18next.t("c.cl"), _aHideToast];
const _aToastMore = (modal) => ["btn btn-warning", () => i18next.t("c.more"), () => { _aHideToast(); modalConstructor(modal); }];
const _aToastLater = ["btn btn-outline-success", () => i18next.t("c.ltr"), _aHideToast];
const TOASTS = {
  espUpdAvail: { tt: "ts.esp.upd.tt", msg: "ts.esp.upd.msg", btns: [_aToastMore("fetchGitReleases"), _aToastLater] },
  rcpUpdAvail: { tt: "ts.zb.upd.tt", msg: "ts.zb.upd.msg", btns: [_aToastMore("flashZB"), _aToastLater] },
  espBetaFb: {
    tt: "ts.esp.beta.tt",
    msg: "ts.esp.beta.msg",
    btns: [
      ["btn btn-warning", () => i18next.t("ts.esp.beta.cnt"), () => window.open("https://t.me/xzg_fw", "_blank")],
      ["btn btn-outline-primary", () => i18next.t("c.cl"), () => { _aHideToast(); localStorage.setItem("beta_feedback", 1); }],
    ],
  },
  anyNetEnbl: { tt: "ts.esp.ane.tt", msg: "ts.esp.ane.msg", btns: [_aToastClose] },
  err: { tt: "c.err", btns: [_aToastClose], autoHide: 10000 },
  irOk: { tt: "p.ir.pr.t", btns: [_aToastClose], autoHide: 5000 },
  noZbFw: { tt: "ts.zb.nzfa.tt", btns: [_aToastClose], autoHide: 10000 },
};

// non-blocking error notice instead of errToast()
function errToast(text) {
  if ($("#toastBody").length) toastConstructor("err", text);
  else alert(text);
}

function toastConstructor(params, text) {
  if (!i18nLoaded) {
    // an API error before the language file is loaded would show raw keys (c.err, c.cl); isInitialized is not
    // enough: it turns true before /json/lang.json arrives
    const later = () => { i18next.off("loaded", later); toastConstructor(params, text); };
    return i18next.on("loaded", later);
  }
  $("#toastButtons").html("");
  $("#toastHeaderText").text("");
  $("#toastBody").text("");
  const t = TOASTS[params];
  if (t) {
    $("#toastHeaderText").text(i18next.t(t.tt));
    $("#toastBody").text(t.msg ? i18next.t(t.msg) : text);
    t.btns.forEach(([cls, label, click]) => $("<button>", { type: "button", class: cls, text: label(), click }).appendTo("#toastButtons"));
    if (t.autoHide) setTimeout(_aHideToast, t.autoHide);
  }
  $(".toast").toast("show");
}

function closeModal() {
  $("#modal").modal("hide");
}

function restartWait() {
  setTimeout(() => modalConstructor("restartWait"), 1000);
}

// SSE client (enabled)
let retryCount = 0;
const maxRetries = 30;
var sourceEvents;

// One masonry setup for every page: a sizer element (half-width column) drives the grid, so half-width cards
// always sit side by side no matter what the first card is. Cards: <div class="col-sm-12 col-md-6 mb-4"> / col-12.
const MASONRY_OPTS = { percentPosition: true, columnWidth: ".msizer", itemSelector: ".masonry > :not(.msizer)" };
function initMasonry() {
  if (typeof $.fn.masonry !== "function") return;
  $(".masonry").each(function () {
    if (!$(this).children(".msizer").length) $(this).prepend('<div class="col-sm-12 col-md-6 msizer"></div>');
    $(this).masonry(MASONRY_OPTS);
  });
}

// Cards change height when values arrive; re-run masonry
function relayoutMasonry() {
  const $m = $(".masonry");
  if (!$m.length || typeof $m.masonry !== "function") return;
  if (!$m.first().data("masonry")) return initMasonry();
  $m.masonry("reloadItems");
  $m.masonry("layout");
}

function connectEvents() {
  if (onLogin) return;
  if (window.location.pathname.startsWith("/login")) {
    return;
  }

  if (retryCount >= maxRetries) {
    errToast(i18next.t("c.cerp"));
    return;
  }

  sourceEvents = new EventSource(deviceIp + "/events", { withCredentials: false, timeout: 200 });

  sourceEvents.addEventListener("open", () => (retryCount = 0), false);

  sourceEvents.addEventListener(
    "error",
    function (e) {
      if (e.target.readyState != EventSource.OPEN) {
        retryCount++;
        setTimeout(function () {
          sourceEvents.close();
          connectEvents();
        }, 250);
      }
    },
    false
  );

  sourceEvents.addEventListener("radio", function (e) {
    const n = parseInt(e.data, 10); // radio_info refreshed this UART (boot fill / role change / identify)
    if ((n === 1 || n === 2) && $("#ri" + n + "model").length) radioLoad(n);
  });

  sourceEvents.addEventListener("pins", function (e) {
    try {
      pinTrace(JSON.parse(e.data)); // every RST/BSL transition (UARTs page)
    } catch (err) {}
  });

  if (typeof zigbeeSse === "function") zigbeeSse(sourceEvents); // zb_* events of the /zigbee page
  if (typeof irSse === "function") irSse(sourceEvents); // ir_* events of the /ir page
  if (typeof bleSse === "function") bleSse(sourceEvents); // ble_* events of the /ble page
  if (typeof automationSse === "function") automationSse(sourceEvents); // automation_* events of the /automation page
  if (typeof radioFwSse === "function") radioFwSse(sourceEvents); // radio_fw events (UARTs page, radiofw.js)
  if (typeof radioScanSse === "function") radioScanSse(sourceEvents); // radioscan events (UARTs page, radioscan.js)
  if (typeof radioOpsSse === "function") radioOpsSse(sourceEvents); // radioops events (UARTs page, radioops.js)

  sourceEvents.addEventListener("root_update", function (e) {
    if (e.data != "finish") {
      Object.assign(updateValues, JSON.parse(e.data));
    } else {
      var navOnly = window.location.pathname != "/"; // other pages: nav icons + .live-stats cards only
      dataReplace(updateValues, navOnly);
      updateTooltips();
      relayoutMasonry();
    }
  });

  sourceEvents.addEventListener(
    "zb.fp",
    function (e) {
      $("#zbFlshPgsTxt").html(i18next.t("md.esp.fu.prgs", { per: e.data }));
      $("#zbFlshPrgs").css("width", e.data + "%");
    },
    false
  );

  sourceEvents.addEventListener(
    "zb.fi",
    function (e) {
      let data = e.data.replaceAll("`", "<br>");

      if (e.data == "start") {
        $("#zbFlshPrgs").removeClass("progress-bar-animated");
        data = i18next.t("md.zg.fu.st");
      }

      if (e.data == "erase") {
        data = i18next.t("md.zg.fu.er");
      }

      if (e.data == "finish") {
        data = i18next.t("md.zg.fu.fn");
        $(".progress").addClass(classHide);
        $(modalBody).css("color", "green");
        setTimeout(() => {
          $(modalBtns).html("");
          modalAddClose();
        }, 1000);
      }

      $("#zbFlshPgsTxt").html(data);
    },
    false
  );

  sourceEvents.addEventListener(
    "zb.ff",
    function (e) {
      const fileName = fileFromUrl(e.data);
      let data;
      if (fileName) {
        data = i18next.t("md.zg.fu.f", { file: fileName });
      } else {
        data = i18next.t("md.zg.fu.nv", { ver: e.data != 0 ? e.data : "Unknown" });
        setTimeout(restartWait, 1250);
      }
      $("#zbFlshPgsTxt").html(data);
    },
    false
  );

  sourceEvents.addEventListener(
    "zb.fe",
    function (e) {
      const data = e.data.replaceAll("`", "<br>");
      $(modalBtns).html("");
      $("#zbFlshPgsTxt").html(data);
      $(".progress").addClass(classHide);
      $(modalBody).html(e.data).css("color", "red");
      modalAddClose();
    },
    false
  );

  sourceEvents.addEventListener(
    "esp.fp",
    function (e) {
      $("#prg").css("width", e.data + "%");
      $("#bar").html(i18next.t("md.esp.fu.prgs", { per: e.data }));
      $("#prg").removeClass("progress-bar-animated");

      if (Math.round(e.data) > 99) {
        setTimeout(function () {
          $("#bar").html(i18next.t("md.esp.fu.ucr")).css("color", "green");

          setTimeout(restartWait, 1000);
        }, 500);
      }
    },
    false
  );
}
// (end of SSE client)

function fileFromUrl(url) {
  const urlParts = url.split("/");
  return urlParts.length > 1 ? urlParts[urlParts.length - 1] : null;
}

function modalAddSpiner() {
  $("<div>", {
    role: "status",
    class: "spinner-border spinner-color",
    append: $("<span>", {
      class: classHide,
    }),
  }).appendTo(modalBtns);
}


function startZbFlash(link) {
  $.get(apiCmdUrl + api.commands.CMD_DNS_CHECK, function () {
    $(modalBtns).html("");
    $(modalBody).html("");

    $("<div>", {
      text: i18next.t("md.esp.fu.wm"),
      class: "my-1 text-sm-center text-danger",
    }).appendTo(modalBody);

    $("<div>", {
      text: fileFromUrl(link),
      class: "my-1 text-sm-center",
    }).appendTo(modalBody);

    modalAddCancel();
    let flashButton = $("<button>", {
      type: "button",
      class: "btn btn-warning",
      text: i18next.t("c.sure"),
      title: i18next.t("md.esp.fu.wm"),
      disabled: true,
      click: function () {
        $.get(apiCmdUrl + api.commands.CMD_ZB_FLASH + "&url=" + link);
        $(modalBtns).html("");
        modalAddSpiner();
        $(modalBody).html("");
        $("<div>", {
          id: "zbFlshPgsTxt",
          text: i18next.t("md.esp.fu.wdm"),
          class: "mb-2 text-sm-center",
        }).appendTo(modalBody);
        $("<div>", {
          class: "progress",
          append: $("<div>", {
            class: "progress-bar progress-bar-striped progress-bar-animated",
            id: "zbFlshPrgs",
            style: "width: 100%; background-color: var(--link-color);",
          }),
        }).appendTo(modalBody);
      },
    }).appendTo(modalBtns);

    let checkSourceEventsInterval = setInterval(function () {
      flashButton.prop("disabled", !sourceEvents);
    }, 100);

    $(modal).on("hidden.bs.modal", function () {
      clearInterval(checkSourceEventsInterval);
    });
  });
}

function _aModalBtn(label, click) {
  $("<button>", { type: "button", class: "btn btn-primary", text: i18next.t(label), click }).appendTo(modalBtns);
}

function modalAddClose() {
  _aModalBtn("c.cl", closeModal);
}

function modalAddCancel() {
  _aModalBtn("c.cancel", closeModal);
}

function updateProgressBar(id, current, min, max) {
  const progressBar = document.getElementById(id);
  if (!progressBar) return;
  const width = ((current - min) / (max - min)) * 100;
  progressBar.style.width = width + "%";

  const css = getComputedStyle(document.documentElement);
  const invert = id == "prgRssi"; // RSSI: higher is better
  const heap = id == "prgHeap" || id == "prgPsramHeap" || id == "prgHeapAll"; // same as status bar: 90 % warn, 95 % bad
  const level = invert
    ? width > 65 ? "success" : width > 30 ? "warning" : "danger"
    : heap
      ? width < 90 ? "success" : width < 95 ? "warning" : "danger"
      : width < 50 ? "success" : width < 80 ? "warning" : "danger";
  progressBar.style.backgroundColor = css.getPropertyValue("--bs-" + level).trim();
}

function findAllVersionsSorted(data, chip) {
  const categories = ["router", "coordinator", "thread"];
  const result = {};

  const deviceName = chip;
  if (!["CC2652P2_launchpad", "CC2652P2_other", "CC2652P7", "CC2652RB"].includes(chip)) console.error("ZB chip detect");

  categories.forEach((category) => {
    if (data[category]) {
      Object.keys(data[category]).forEach((subCategory) => {
        if (subCategory.startsWith(deviceName)) {
          Object.keys(data[category][subCategory]).forEach((file) => {
            const fileInfo = data[category][subCategory][file];
            if (!result[category]) {
              result[category] = [];
            }
            result[category].push({ file, ver: fileInfo.ver, link: fileInfo.link, notes: fileInfo.notes, baud: fileInfo.baud });
          });
        }
      });
    }
  });

  for (const category in result) {
    result[category].sort((a, b) => b.ver - a.ver);
  }

  return result;
}

// Function definition outside the switch-case
function createReleaseBlock(file, deviceType) {
  let deviceName;
  let deviceIcon;
  let buttonClass;

  if (deviceType == 1) {
    deviceName = i18next.t("md.zb.dtc");
    buttonClass = "btn btn-outline-danger";
    deviceIcon = "📡";
  } else if (deviceType == 2) {
    deviceName = i18next.t("md.zb.dtr");
    buttonClass = "btn btn-outline-success";
    deviceIcon = "🛰️";
  } else if (deviceType == 3) {
    deviceName = i18next.t("md.zb.dtt");
    buttonClass = "btn btn-outline-primary";
    deviceIcon = "🚀";
  }

  const uniqueId = "release-" + Math.random().toString(36).substr(2, 9);

  const releaseBlock = $("<div>", { class: "release-block", style: "margin-bottom: 20px;" });
  const headerAndButtonContainer = $("<div>", { class: "d-flex justify-content-between align-items-start" }).appendTo(
    releaseBlock
  );

  const emojiBlock = $("<span>", { text: deviceIcon }).css("margin-right", "5px").appendTo(headerAndButtonContainer);
  const header = $("<h5>", {
    id: uniqueId + "-header",
    class: "mb-0",
    text: file.ver,
    style: "cursor: pointer;",
  }).appendTo(headerAndButtonContainer);

  setTitleAndActivateTooltip(emojiBlock[0], deviceName);
  setTitleAndActivateTooltip(header[0], i18next.t("md.zb.cte"));

  const buttonContainer = $("<div>", { class: "d-flex align-items-start" }).appendTo(headerAndButtonContainer);
  const button = $("<a>", {
    class: buttonClass,
    click: function () {
      startZbFlash(file.link + "?b=" + file.baud);
      let tooltipInstance = bootstrap.Tooltip.getInstance(this);
      if (tooltipInstance) {
        tooltipInstance.hide();
      }
    },
    "data-bs-toggle": "tooltip",
    title: file.link,
    text: i18next.t("c.inst"),
    role: "button",
  })
    .css("white-space", "nowrap")
    .appendTo(buttonContainer);

  setTitleAndActivateTooltip(button[0], file.link);

  const addDesc = (md) => {
    $("<div>", { id: uniqueId + "-description", class: "mt-2 release-description", html: mdHtml(md), style: "display: none;" }).appendTo(releaseBlock);
    $("<hr>").appendTo(releaseBlock);
  };
  if (file.notes.endsWith(".md")) $.get(ghUrl(file.notes), addDesc);
  else addDesc(file.notes);

  $(document).on("click", `#${uniqueId}-header`, function () {
    $(`#${uniqueId}-description`).toggle();
  });

  return releaseBlock;
}

function _bModalBtn(cls, text, click) {
  return $("<button>", { type: "button", class: "btn " + cls, text, click }).appendTo("#modal .modal-footer");
}

// replace the modal content by the "please wait" bar
function _bModalWait() {
  $("#modal .modal-footer").html("");
  modalAddSpiner();
  $("#modal .modal-body").html("");
  $("<div>", { id: "bar", text: i18next.t("md.esp.fu.wdm"), class: "mb-2 text-sm-center" }).appendTo("#modal .modal-body");
}

function modalConstructor(type, params) {
  const headerText = "#modal .modal-title";
  const headerBtnClose = "#modal .modal-btn-close";
  const modalBody = "#modal .modal-body";
  const modalBtns = "#modal .modal-footer";
  $(headerText).text("").css("color", "");
  $(modalBody).empty().css({ color: "", maxHeight: "500px", overflowY: "auto" });

  $(modalBtns).html("");
  switch (type) {
    case "multiCfg":
      $(headerText).text(i18next.t("md.esp.mc.tt")).css("color", "yellow");
      $(modalBody).html(i18next.t("md.esp.mc.mi"));

      const optionsArray = JSON.parse(params);

      const selectElement = document.createElement("select");
      selectElement.className = "form-select mt-2";

      optionsArray.forEach((option) => {
        const optionElement = document.createElement("option");
        optionElement.value = option;
        optionElement.textContent = option;
        selectElement.appendChild(optionElement);
      });

      $(modalBody).append(selectElement);

      _bModalBtn("btn-warning", i18next.t("c.sure"), function () {
        _bModalWait();
        $.get(apiCmdUrl + api.commands.CMD_BRD_NAME + "&board=" + selectElement.value, () => location.reload()).fail((x) => {
          errToast(x.responseText || x.status); // e.g. a pin of that board is taken by the PSRAM
          location.reload();
        });
      });

      modalAddCancel();
      break;
    case "flashESP":
      $(headerText).text(i18next.t("md.esp.fu.tt")).css("color", "red");
      $(modalBody).html(i18next.t("md.esp.fu.lfm"));
      $("<div>", {
        text: i18next.t("md.esp.fu.wm"),
        class: "my-1 text-sm-center text-danger",
      }).appendTo(modalBody);

      modalAddCancel();
      $("<button>", {
        type: "button",
        class: "btn btn-warning",
        text: i18next.t("c.sure"),
        title: i18next.t("md.esp.fu.wm"),
        click: function () {
          _bModalWait();
          $("<div>", {
            class: "progress",
            append: $("<div>", {
              class: "progress-bar progress-bar-striped progress-bar-animated",
              id: "prg",
              style: "width: 100%; background-color: var(--link-color);",
            }),
          }).appendTo(modalBody);
          $.ajax({
            url: "/update",
            type: "POST",
            data: params.get("update"),
            contentType: "application/octet-stream",
            processData: false,
            error: (x, t, err) => console.log("Error:", err),
          });
        },
      }).appendTo(modalBtns);
      break;
    case "fetchGitReleases":
      $(headerText).text(i18next.t("md.esp.fu.tt"));
      $(modalBody).html(i18next.t("md.esp.fu.fri"));
      modalAddSpiner();

      fetchReleaseData()
        .then((t) => {
          modalConstructor("espGitVersions", {
            releases: t,
          });
        })
        .catch((t) => {
          console.error("release:", t);
          $(modalBody).empty();
          $(modalBtns).empty();
          $("<div>", { class: "text-danger", text: i18next.t("p.to.fu.fail") + ": " + (t && t.message ? t.message : t) }).appendTo(modalBody);
          $("<a>", { href: "https://github.com/xyzroe/XZG/releases", target: "_blank", rel: "noopener", text: "github.com/xyzroe/XZG/releases" }).appendTo($("<div>", { class: "mt-2" }).appendTo(modalBody));
          modalAddClose();
        });
      break;
    case "flashZBM":
      $(headerText).text(i18next.t("md.zb.ot")).css("color", "red");
      break;

    case "flashZB":
      $(headerText).text(i18next.t("md.zb.ot")).css("color", "red");

      $(modalBody).html(i18next.t("md.zb.rfm"));
      modalAddSpiner();

      $.get(ghUrl(zbFwInfoUrl))
        .then((data) => {
          const json = JSON.parse(data);
          return $.get(apiParamUrl + "zbHwVer").then((chip) => {
            return findAllVersionsSorted(json, chip);
          });
        })
        .then((fw) => {
          $(modalBody).html("");
          $(modalBtns).html("");
          modalAddClose();

          [["coordinator", 1, "md.zb.ncf"], ["router", 2, "md.zb.nrf"], ["thread", 3, "md.zb.ntf"]].forEach(([k, type, none]) => {
            if (fw[k] && fw[k].length > 0) fw[k].forEach((file) => createReleaseBlock(file, type).appendTo("#modal .modal-body"));
            else $("<div>", { text: i18next.t(none), class: "alert alert-warning" }).appendTo("#modal .modal-body");
          });
        })
        .fail((error) => {
          $(modalBody).html(i18next.t("md.zb.efr")).css("color", "red");
          $(modalBtns).html("");
          modalAddClose();
          console.error(error);
        });

      break;
    case "factoryResetWarning":
      $(headerText).text(i18next.t("md.esp.fr.tt")).css("color", "red");
      $(modalBody).text(i18next.t("md.esp.fr.msg")).css("color", "red");
      modalAddCancel();
      _bModalBtn("btn-danger", i18next.t("c.sure"), function () {
        $.get(apiCmdUrl + api.commands.CMD_ESP_FAC_RES + "&conf=1");
        modalConstructor("restartWait");
      });
      break;

    case "genConfig":
      $(headerText).text(i18next.t("p.zi.cfg.tt")); // Заголовок модального окна
      $(modalBody).empty(); // Очищаем тело модального окна
      $(modalBtns).empty(); // Очищаем кнопки модального окна

      // Добавляем HTML конфигуратора в модальное окно
      const configCard = `
              <div class="card">
                  
                  <div class="card-body">
                      <div class="row">
                          <div class="col-sm-12">
                              <div class="form-group">
                                  <div class="alert alert-warning d-none" role="alert" id="apAlert" data-i18n="p.zi.cfg.alarm"></div>
                                  <label for="generatedFile" data-i18n="p.zi.cfg.sel"></label>
                                  <label>
                                      <div class="ms-1 form-check form-check-inline">
                                          <input class="form-check-input" type="radio" name="generatorType" id="z2m" checked="checked" onclick="generateConfig(this.id)">
                                          <label class="form-check-label" for="z2m">Zigbee2MQTT</label>
                                      </div>
                                      <div class="form-check form-check-inline">
                                          <input class="form-check-input" type="radio" name="generatorType" id="zha" onclick="generateConfig(this.id)">
                                          <label class="form-check-label" for="zha">ZHA</label>
                                      </div>
                                      <div class="form-check form-check-inline">
                                          <input class="form-check-input" type="radio" name="generatorType" id="usb" onclick="generateConfig(this.id)">
                                          <label class="form-check-label" for="usb">USB</label>
                                      </div>
                                  </label>
                                  <textarea class="form-control mb-2" id="generatedFile" name="file" rows="12"></textarea>
                                  <div class="col-12 d-flex justify-content-center">
                                      <button type="button" class="btn btn-outline-primary col-sm-12 col-md-4" onclick="copyCode();closeModal()">
                                          <svg class="card_icon" viewBox="0 0 16 16">
                                              <use id="clipIco" xlink:href="/img/icons.svg#clipboard2" />
                                          </svg>
                                          <span data-i18n="c.cc"></span>
                                      </button>
                                  </div>
                              </div>
                          </div>
                      </div>
                    </div>
              </div>
          `;

      $(modalBody).html(configCard);
      generateConfig("z2m");

      break;
    case "espGitVersions":
      $(headerText).text(i18next.t("md.esp.fu.gvt"));
      params.releases.forEach((release) => {
        const releaseBlock = $("<div>", { class: "release-block", style: "margin-bottom: 20px;" });
        const head = $("<div>", { class: "d-flex justify-content-between align-items-start" }).appendTo(releaseBlock);
        const title = $("<div>").appendTo(head);
        $("<h5>", { class: "mb-0 d-inline", text: release.tag_name }).appendTo(title);
        if (release.prerelease) $("<span>", { class: "badge bg-secondary ms-2", text: i18next.t("p.to.fu.pre") }).appendTo(title);
        if (release.published_at) $("<div>", { class: "small text-muted", text: new Date(release.published_at).toLocaleDateString() }).appendTo(title);
        // only a release with a manifest.json carries a firmware this updater can install
        const ok = (release.assets || []).some((x) => x.name === "manifest.json");
        if (ok) {
          $("<button>", {
            type: "button",
            class: "btn btn-outline-warning",
            text: i18next.t("c.inst"),
            title: i18next.t("c.inst") + " " + release.tag_name,
            click: () => {
              closeModal();
              fwuPick(release.tag_name);
            },
          })
            .css("white-space", "nowrap")
            .appendTo(head);
        } else {
          $("<span>", { class: "small text-muted text-end", text: i18next.t("p.to.fu.nofw") }).appendTo(head);
        }
        const body = release.body || "";
        $("<div>", {
          class: "mt-2 release-description",
          html: mdHtml(body),
        }).appendTo(releaseBlock);
        $("<hr>").appendTo(releaseBlock);
        releaseBlock.appendTo("#modal .modal-body");
      });
      if (!params.releases.length) $("<div>", { class: "text-muted", text: i18next.t("p.to.fu.norel") }).appendTo("#modal .modal-body");
      modalAddClose();
      break;
    case "restartWait":
      $(headerText).text(i18next.t("md.esp.rst.tt"));
      $(modalBody).html(i18next.t("md.esp.rst.msg"));
      $("<div>", {
        role: "status",
        class: "spinner-border spinner-color",
        append: $("<span>", {
          class: classHide,
        }),
      }).appendTo(modalBtns);
      // the old firmware answers for a moment after the request: wait until it was down (or 20 s passed), then open the page
      // that answers now (app, loader or bridge)
      var waitDone = false;
      xzgFollow(
        (w, down, ms) => waitDone || (w !== "down" && (down || ms > 20000)),
        () => {
          if (waitDone) return;
          waitDone = true;
          clearTimeout(timeoutTmr);
          closeModal();
          window.location = "/";
        }
      );
      var timeoutTmr = setTimeout(function () {
        waitDone = true;
        $(modalBtns).html("");
        $(modalBody).text(i18next.t("md.esp.rst.nrps")).css("color", "red");
        _bModalBtn("btn-warning", i18next.t("c.cl"), closeModal);
      }, 60000);
      break;
    case "saveOk": // pages applied live (no reboot): plain confirmation
      $(headerText).text(i18next.t("md.ss.tt"));
      $(modalBody).text(i18next.t("md.ss.msg"));
      _bModalBtn("btn-primary", i18next.t("c.ok"), closeModal);
      break;

    default:
      break;
  }
  $("#modal").modal("show");
}

function showWifiCreds() {
  $("#collapseWifiPass").collapse("show");
}

const _bWifiEnc = { 0: "OPEN", 1: "WEP", 2: "WPA PSK", 3: "WPA2 PSK", 4: "WPA WPA2 PSK", 6: "WPA3 PSK", 7: "WPA2 WPA3 PSK" };

function getWifiList() {
  $("#collapseWifiPass").collapse("hide");
  $("#wifiScanPreloader").removeClass(classHide);
  $("#wifiScanButton").addClass(classHide);
  $("#wifiEnbl").prop(chck, true);
  applyDeps();
  $.get(apiLink + api.actions.API_STARTWIFISCAN, function () {
    const tmrUpdWifi = setInterval(function () {
      $.get(apiLink + api.actions.API_WIFISCANSTATUS, function (data) {
        if (!data.scanDone) return;
        if (!data.wifi) {
          errToast(i18next.t("p.ne.wifi.nnf"));
        } else {
          if (data.wifi.length > 0) {
            data.wifi.forEach((elem) => {
              // SSIDs come from any access point nearby: text only, never markup
              const $row = $("<tr class='ssidSelector'>").attr("data-ssid", String(elem.ssid ?? "")).appendTo("#wifiTable");
              [elem.ssid, _bWifiEnc[elem.secure] ?? "?", elem.channel, elem.rssi].forEach((v) => $("<td>").text(String(v ?? "")).appendTo($row));
            });
            $("#wifiScanPreloader").addClass(classHide);
            clearInterval(tmrUpdWifi);
            $(".ssidSelector").click(function (elem) {
              $("#wifiSsid").val(elem.currentTarget.getAttribute("data-ssid"));
              $("#wifiPass").val("");
              $("#collapseWifiPass").collapse("show");
            });
          } else {
            $("#wifiScanPreloader").addClass(classHide);
            $("#wifiScanButton").removeClass(classHide);
          }
        }
      });
    }, 2000);
  });
}

function isMobile() {
  return window.innerWidth <= 767 && "ontouchstart" in document.documentElement;
}

function sidenavAutoclose(now) {
  if (now) {
    $("#sidenav").removeClass("sidenav-active");
  } else {
    setTimeout(() => {
      $("#sidenav").removeClass("sidenav-active");
    }, 5000); //timeout hide sidenaw
  }
}

function setupSwipeHandler() {
  document.addEventListener("touchstart", handleSwipe, false);
  document.addEventListener("touchend", handleSwipe, false);
  var startPoint;
  let touchedElement;

  function handleSwipe(event) {
    if (event.type == "touchstart") {
      startPoint = event.touches[0].clientX;
      touchedElement = $(event.target);
    } else if (event.type == "touchend") {
      let endPoint = event.changedTouches[0].clientX;

      if (endPoint - startPoint > 80) {
        $("#sidenav").addClass("sidenav-active");
      } else if (endPoint === startPoint && !touchedElement.closest(".ui_set").length) {
        $("#sidenav").removeClass("sidenav-active");
      }
    }
  }
}


// Generic enable-groups: any control with data-dep="#checkbox[,#other,!#third]" is disabled unless every listed
// checkbox is on ("!" = must be off, e.g. static IP fields: "#ethEnbl,!#ethDhcp") and enabled itself, so chains
// (broker -> Home Assistant -> prefix) work. Disabled fields are not submitted.
function applyDeps() {
  for (let pass = 0; pass < 3; pass++) {
    $("[data-dep]").each(function () {
      const ok = String($(this).data("dep")).split(",").every((t) => {
        t = t.trim();
        const neg = t[0] === "!";
        // the Network page has status cells with the same id as the checkbox (loaded by [id=...]): only checkboxes count
        const id = (neg ? t.slice(1) : t).replace(/^#/, ""); // [id=..] matches every duplicate (a plain #id returns only the first)
        const eq = id.indexOf("="); // "#sel=1": a select must have this value (and be enabled itself)
        if (eq > 0) {
          const sel = $("[id='" + id.slice(0, eq) + "']").filter("select");
          const on = sel.length && sel.val() === id.slice(eq + 1) && !sel.prop(disbl);
          return neg ? !on : on;
        }
        const c = $("[id='" + id + "']").filter(":checkbox");
        return c.length && (neg ? !c.prop(chck) : c.prop(chck) && !c.prop(disbl));
      });
      $(this).prop(disbl, !ok);
    });
  }
}
$(document).on("change", "input[type=checkbox], select", applyDeps);

// ---------- IPv6 (Network page) ----------
// Loose IPv6 literal check (the device validates again): hex groups, one "::", optional dotted IPv4 tail and %zone
function isIPv6(s) {
  s = String(s || "").replace(/%[\w.-]+$/, "");
  if (!/^[0-9a-fA-F:.]+$/.test(s) || s.indexOf(":") < 0 || (s.match(/::/g) || []).length > 1) return false;
  let parts = s.split(":");
  const tail = parts[parts.length - 1];
  let groups = parts.length;
  if (tail.indexOf(".") >= 0) {
    if (!/^(\d{1,3}\.){3}\d{1,3}$/.test(tail)) return false;
    groups++;
  }
  if (s.indexOf("::") < 0 && groups !== 8) return false;
  if (groups > 8) return false;
  return parts.every((p, i) => p === "" ? (s.indexOf("::") >= 0) : i === parts.length - 1 && p.indexOf(".") >= 0 ? true : /^[0-9a-fA-F]{1,4}$/.test(p));
}
function net6FormOk(form) {
  let ok = true;
  $(form).find("[data-v6]:enabled").each(function () {
    const v = String(this.value || "").trim();
    let good = !v && this.dataset.v6 === "ip";
    if (v) {
      if (this.dataset.v6 === "addr") {
        const m = v.match(/^([^/]+)(?:\/(\d{1,3}))?$/);
        good = !!m && isIPv6(m[1]) && !/^fe[89ab]/i.test(m[1]) && (!m[2] || (+m[2] >= 1 && +m[2] <= 128));
      } else good = isIPv6(v);
    }
    this.classList.toggle("is-invalid", !good);
    this.title = good ? "" : i18next.t("p.ne.v6.bad");
    ok = ok && good;
  });
  return ok;
}
function net6Render(d) {
  const tb = document.querySelector("#ip6Status tbody");
  if (!tb) return;
  const t = (k) => i18next.t(k);
  const rows = [];
  [["eth", "p.ne.descEth"], ["wifi", "p.ne.descWifi"], ["ap", "p.ne.ap"]].forEach(([k, n]) => {
    const i = d[k];
    if (!i) return;
    const ok = (i.addr || []).filter((a) => a.st !== "dup");
    const list = ok.length
      ? ok.map((a) => {
          const txt = a.a + (a.len ? "/" + a.len : "") + (a.st === "ok" ? "" : " (" + a.st + ")");
          return a.t === "ll" ? uiEsc(txt) : '<a href="http://[' + uiEsc(a.a) + ']/">' + uiEsc(txt) + "</a>";
        }).join("<br>")
      : uiEsc(t("p.ne.v6.none"));
    rows.push("<tr><td>" + uiEsc(t(n)) + "</td><td>" + list + "</td></tr>");
    if ((i.gw || []).length) rows.push("<tr><td>" + uiEsc(t("p.ne.v6.gwl")) + "</td><td>" + i.gw.map(uiEsc).join("<br>") + "</td></tr>");
  });
  if ((d.dns || []).length) rows.push("<tr><td>" + uiEsc(t("p.ne.dns")) + "</td><td>" + d.dns.map(uiEsc).join("<br>") + "</td></tr>");
  uiSetHtml(tb, rows.join(""));
}



// ---------- Tools page: crash dump + firmware slots (GET /partinfo) ----------
let partInfo = null, partRoot = null, partI18nHooked = false;
function partsRender() {
  if (!partInfo || !$("#appSlots").length) return;
  renderCrashDump(partInfo);
  renderParts(partInfo);
  $(".masonry").masonry();
}
function partsPageInit() {
  if (!partI18nHooked && typeof i18next !== "undefined" && typeof i18next.on === "function") {
    partI18nHooked = true; // i18next may still be loading when /partinfo answers: re-render once ready / on language change
    ["loaded", "initialized", "languageChanged"].forEach((e) => i18next.on(e, partsRender));
  }
  $.getJSON("/api?action=1&param=root").done((r) => { partRoot = r; partsRender(); });
  $.getJSON("/partinfo")
    .done((d) => {
      partInfo = d;
      partsRender();
    })
    .fail(() => $("#cdState").text("-"));
}

function renderCrashDump(d) {
  const c = d.coredump || {};
  $("#cdButtons, #cdHint").prop("hidden", !c.present);
  if (!c.present) {
    $("#cdState").text(i18next.t("p.to.cdn"));
    $("#cdSummary").prop("hidden", true);
    return;
  }
  $("#cdState").text(i18next.t("p.to.cdp") + ", " + (c.size / 1024).toFixed(1) + " KB").removeClass("text-muted").addClass("text-danger");
  const s = c.summary;
  let t = "";
  if (c.reason) t += c.reason + "\n";
  if (s) {
    t += i18next.t("p.to.cdt") + ": " + s.task + "  PC: " + s.pc + "  cause: " + s.cause + "\n";
    if (s.backtrace && s.backtrace.length) t += "BT: " + s.backtrace.join(" ") + "\n";
    t += "ELF SHA: " + s.elfSha;
  }
  t += (t ? "\n" : "") + i18next.t("p.to.cdl") + ": " + d.reset;
  $("#cdSummary").text(t).prop("hidden", false);
}

function cdReport() {
  const d = partInfo, c = d.coredump, s = c.summary || {};
  let body = "**Firmware:** " + d.fw + "\n**ESP-IDF:** " + d.idf + "\n**GCC:** " + d.gcc + "\n**Chip:** " + d.chip + "\n**Board:** " + d.board +
    "\n**Reset reason:** " + d.reset + "\n\n";
  if (c.reason) body += "**Panic:** " + c.reason + "\n";
  if (s.task) {
    body += "**Task:** " + s.task + "\n**PC:** " + s.pc + " (cause " + s.cause + ")\n";
    if (s.backtrace && s.backtrace.length) body += "**Backtrace:** " + s.backtrace.join(" ") + "\n";
    body += "**ELF SHA:** " + s.elfSha + "\n";
  }
  body += "\nPlease attach the downloaded coredump.bin\n";
  const title = "Crash: " + (s.task ? s.task + " @ " + s.pc : "core dump") + " (" + d.fw + ")";
  let url = "https://github.com/xyzroe/XZG/issues/new?title=" + encodeURIComponent(title) + "&body=" + encodeURIComponent(body);
  while (url.length > 1900 && s.backtrace && s.backtrace.length > 2) {
    // too long for a URL: drop backtrace entries from the end
    s.backtrace.pop();
    body = body.replace(/\*\*Backtrace:\*\*.*\n/, "**Backtrace:** " + s.backtrace.join(" ") + "\n");
    url = "https://github.com/xyzroe/XZG/issues/new?title=" + encodeURIComponent(title) + "&body=" + encodeURIComponent(body);
  }
  window.open(url, "_blank", "noopener");
}

function cdClear() {
  if (!confirm(i18next.t("p.to.cdq"))) return;
  $.post("/coredump/erase")
    .done(() => partsPageInit())
    .fail((x) => errToast(i18next.t("p.to.cdf") + ": " + (x.responseText || x.status)));
}

function renderParts(d) {
  const $b = $("#appSlots").empty();
  const r = partRoot || {};
  const bad = r.persistState && r.persistState !== "ok";
  if (bad) $("<div>", { class: "alert alert-danger py-1 small" }).text(i18next.t("p.to.pcor")).appendTo($b);
  const kb = (n) => (n >= 1024 ? (n / 1024).toFixed(n % 1024 ? 1 : 0) + " MB" : n + " KB");
  const $t = $("<table>", { class: "table table-sm small mb-2" }).appendTo($b);
  $("<thead>").append($("<tr>").append(["p.to.pn", "p.to.pt", "p.to.po", "p.to.ps", "p.to.pu"].map((k) => $("<th>").text(i18next.t(k))))).appendTo($t);
  const tb = $("<tbody>").appendTo($t);
  (d.parts || []).forEach((q) => {
    let used = "";
    if (q.label === "littlefs" && r.espFsSize) used = kb(r.espFsUsed) + " / " + kb(r.espFsSize);
    else if (q.label === "persist") used = bad ? i18next.t("p.to.pst_" + r.persistState, { defaultValue: r.persistState }) : r.persistSize ? kb(r.persistUsed) + " / " + kb(r.persistSize) : "";
    else if (q.type === 0 && (d.app || []).concat(d.loader ? [d.loader] : []).some((a) => a.label === q.label && !a.empty)) {
      const a = (d.app || []).concat([d.loader]).find((x) => x.label === q.label);
      used = (a.version || "") + (a.running ? " \u25cf" : "");
    }
    const $tr = $("<tr>", { class: q.label === "persist" && bad ? "table-danger" : "" }).appendTo(tb);
    [q.label, q.type + "/" + q.sub, q.addr, kb(q.size / 1024), used].forEach((v) => $("<td>").text(v).appendTo($tr));
  });
  if (d.loader && !d.loader.empty) $("<div>", { class: "small text-muted" }).text(i18next.t("p.to.ldr") + ": " + d.loader.version + ", proto " + d.loader.proto).appendTo($b);
}

// Settings restore: the whole backup file goes to /restore, the device reboots with the restored config
function restoreBackup(input) {
  const f = input.files[0];
  input.value = "";
  if (!f) return;
  f.text().then((txt) => {
    $.ajax({ type: "POST", url: "/restore", data: txt, contentType: "application/json", processData: false })
      .done((r) => {
        if (r !== "restart") alert(r.replace(/^restart: /, "")); // a note to confirm: IP lists that would lock you out
        modalConstructor("restartWait");
      })
      .fail((x) => errToast(i18next.t("p.to.bkf") + ": " + (x.responseText || x.status)));
  });
}

// Fill the VPN form from a standard WireGuard .conf (Address, ListenPort, PrivateKey / PublicKey, PresharedKey, AllowedIPs, Endpoint, PersistentKeepalive)
function wgImportConf(input) {
  const f = input.files[0];
  if (!f) return;
  f.text().then((txt) => {
    const c = {};
    txt.split(/\r?\n/).forEach((l) => {
      const m = l.match(/^\s*(\w+)\s*=\s*(.*?)\s*$/);
      if (m) c[m[1].toLowerCase()] = m[2];
    });
    const mask = (n) => { const m = n ? (0xffffffff << (32 - n)) >>> 0 : 0; return [m >>> 24, (m >>> 16) & 255, (m >>> 8) & 255, m & 255].join("."); };
    const set = (id, v) => v !== undefined && $("#" + id).val(v);
    const [aip, apfx] = (c.address || "").split(",")[0].split("/");
    const [pip, ppfx] = ((c.allowedips || "").split(",").map((x) => x.trim()).find((x) => /^\d+\.\d+\.\d+\.\d+\//.test(x)) || "0.0.0.0/0").split("/");
    const ep = (c.endpoint || "").match(/^(.*):(\d+)$/);
    set("wgLocalIP", aip);
    set("wgLocalSubnet", mask(parseInt(apfx || "24", 10)));
    set("wgLocalPort", c.listenport || "");
    set("wgLocalPrivKey", c.privatekey);
    set("wgPreSharedKey", c.presharedkey || "");
    set("wgEndPubKey", c.publickey);
    set("wgAllowedIP", pip);
    set("wgAllowedMask", mask(parseInt(ppfx, 10)));
    set("wgKeepalive", c.persistentkeepalive || "0");
    if (ep) {
      set("wgEndAddr", ep[1].replace(/^\[|\]$/g, ""));
      set("wgEndPort", ep[2]);
    }
    $("#wgMakeDefault").prop(chck, pip === "0.0.0.0" && ppfx === "0");
    $("#wgEnable").prop(chck, true).trigger("change");
    input.value = "";
  });
}

function SeqInputDsbl(state) {
  $("#webUser, #webPass").prop(disbl, state);
}

function SeqInputDsblFw(state) {
  $("#fwIp, #fwMask").prop(disbl, state);
}

// ---------- Tools page: file manager (/fs/*) ----------
const FB_ROOT = "/"; // virtual: the list of partitions, the firmware knows only the mounts below it
const FB_PARTS = ["fs_data", "persist"];
const fbWritable = (p) => p === "/fs_data" || p.startsWith("/fs_data/"); // persist is read-only
let fbPath = FB_ROOT;
const fbEnc = (p) => encodeURIComponent(p).replace(/%2F/g, "/");
const fbSize = (n) => (n < 1024 ? n + " B" : n < 1048576 ? (n / 1024).toFixed(1) + " KB" : (n / 1048576).toFixed(2) + " MB");
function fbErr(x) {
  errToast(i18next.t("p.to.fbe") + ": " + (x.responseText || x.statusText || x.status));
}
function fbCrumbs() {
  const $c = $("#fbCrumbs").empty();
  const parts = fbPath.split("/").filter(Boolean);
  let acc = "";
  [""].concat(parts).forEach((seg, i) => {
    if (i) acc += "/" + seg;
    const p = acc || FB_ROOT;
    if (i > 1) $c.append(" / ");
    else if (i) $c.append(" ");
    $("<a>", { href: "#" }).text(i ? seg : "/").on("click", (e) => { e.preventDefault(); fbList(p); }).appendTo($c);
  });
}
// Upload and new folder work only inside a writable partition
function fbControls() {
  const ro = !fbWritable(fbPath);
  $("#fbCrumbs").parent().find("input[type=file], button[onclick='fbMkdir()']").prop("disabled", ro)
    .filter("input").parent().toggleClass("disabled", ro);
}
function fbRoot() {
  fbCrumbs();
  fbControls();
  $("#fbSpace").css("width", "0%").removeClass("bg-danger");
  $("#fbSpaceTxt").text("");
  const $t = $("#filelist tbody").empty();
  FB_PARTS.forEach((n) => {
    const $r = $("<tr>").appendTo($t);
    $("<td class='col-min-width'>").text("📁").appendTo($r);
    $("<a>", { href: "#" }).text(n).on("click", (e) => { e.preventDefault(); fbList(FB_ROOT + n); }).appendTo($("<td>").appendTo($r));
    $r.append("<td></td><td></td>");
  });
  $(".masonry").masonry();
}
function fbList(path) {
  if (path) fbPath = path;
  if (fbPath === FB_ROOT) return fbRoot();
  $.getJSON("/fs/list?path=" + fbEnc(fbPath))
    .done((d) => {
      fbPath = d.path;
      fbCrumbs();
      fbControls();
      const pct = d.total ? Math.round((d.used * 100) / d.total) : 0;
      $("#fbSpace").css("width", pct + "%").toggleClass("bg-danger", pct > 90);
      $("#fbSpaceTxt").text(i18next.t("p.to.fbs", { u: fbSize(d.used), t: fbSize(d.total), f: fbSize(d.total - d.used) }));
      const $t = $("#filelist tbody").empty();
      const up = fbPath.slice(0, fbPath.lastIndexOf("/")) || FB_ROOT;
      $("<tr><td>📁</td><td colspan=3></td></tr>").appendTo($t).find("td:eq(1)").append($("<a>", { href: "#" }).text("..").on("click", (e) => { e.preventDefault(); fbList(up); }));
      d.items.forEach((it) => {
        const full = fbPath + "/" + it.n;
        const $r = $("<tr>").appendTo($t);
        $("<td class='col-min-width'>").text(it.d ? "📁" : "📄").appendTo($r);
        const $n = $("<td>").appendTo($r);
        const $a = $("<a>", { href: it.d ? "#" : "/fs/get?dl=1&path=" + fbEnc(full) }).text(it.n).appendTo($n);
        if (it.d) $a.on("click", (e) => { e.preventDefault(); fbList(full); });
        $("<td>").text(it.d ? "" : fbSize(it.s)).appendTo($r);
        const $b = $("<td class='text-end text-nowrap'>").appendTo($r);
        if (!it.d && it.s <= 65536 && /\.(txt|json|html?|css|js|csv|log|conf|md)$/i.test(it.n)) {
          $("<button>", { class: "btn btn-sm btn-outline-secondary me-1", title: i18next.t("p.to.fbv") }).text("👁").on("click", () => fbView(full)).appendTo($b);
        }
        if (fbWritable(full)) $("<button>", { class: "btn btn-sm btn-outline-danger", title: i18next.t("p.to.fbx") }).text("✖").on("click", () => fbDel(full, it)).appendTo($b);
      });
      $(".masonry").masonry();
    })
    .fail((x) => { fbErr(x); fbList(FB_ROOT); });
}
function fbView(full) {
  $.ajax({ url: "/fs/get?path=" + fbEnc(full), dataType: "text" }).done((t) => {
    $("#fbViewT").text(full);
    $("#fbViewB").text(t);
    bootstrap.Modal.getOrCreateInstance("#fbView").show();
  }).fail(fbErr);
}
function fbDel(full, it) {
  const warn = !it.d && /\.(gz|html?|css|js|ico|svg)$/i.test(it.n);
  if (!confirm(i18next.t(warn ? "p.to.fbw" : "p.to.fbd", { n: it.n }))) return;
  $.post("/fs/del?path=" + fbEnc(full)).done(() => fbList()).fail(fbErr);
}
function fbMkdir() {
  const n = (prompt(i18next.t("p.to.fbm")) || "").trim();
  if (!n) return;
  if (/[\/\\]/.test(n)) return errToast(i18next.t("p.to.fbe"));
  $.post("/fs/mkdir?path=" + fbEnc(fbPath + "/" + n)).done(() => fbList()).fail(fbErr);
}
function fbUpload(input) {
  const f = input.files[0];
  input.value = "";
  if (!f) return;
  $("#fbUpWrap").prop("hidden", false);
  $("#fbUp").css("width", "0%");
  $.ajax({
    type: "POST", url: "/fs/put?path=" + fbEnc(fbPath + "/" + f.name), data: f, processData: false, contentType: "application/octet-stream",
    xhr: () => { const x = $.ajaxSettings.xhr(); x.upload.onprogress = (e) => e.lengthComputable && $("#fbUp").css("width", (e.loaded * 100) / e.total + "%"); return x; },
  }).done(() => fbList()).fail(fbErr).always(() => setTimeout(() => $("#fbUpWrap").prop("hidden", true), 800));
}

// ---- UARTs page: radio role + identity cache per UART (/api?param=radioInfo) ----
const radioPollTmr = {};

// Role -> card content, re-rendered on every role select change. RAW: manual pins only; Z-Stack / EZSP: + identity,
// sequence and probe buttons. Until the new role is saved those buttons are shown but disabled (the firmware answers 409
// for the unsaved role) and the identity block shows a placeholder; manual pins stay active.
const radioSavedRole = { 1: 0, 2: 0 };
const radioLast = {};
let radioI18nHooked = false;

function radioCurRole(n) {
  const v = parseInt($("#uart" + n + "Role").val(), 10);
  return isNaN(v) ? radioSavedRole[n] : v;
}

function radioUnsaved(n) {
  return radioCurRole(n) !== radioSavedRole[n];
}

// Port mode (0 network, 1 USB, 2 local Zigbee): only network has a TCP socket; USB and local each on one UART at most
function uartModeUi(n, m) {
  const other = 3 - n;
  $("#uart" + n + "TcpPort").prop("disabled", m !== "0");
  if (m !== "0" && $("#uart" + other + "Mode").val() === m) {
    $("#uart" + other + "Mode").val("0");
    $("#uart" + other + "TcpPort").prop("disabled", false);
  }
}

function radioApplyRole(n, role) {
  if (role === undefined) role = radioCurRole(n);
  const $c = $("#radioCard" + n);
  const unsaved = role !== radioSavedRole[n];
  $("#ri" + n + "box").prop("hidden", role === 0);
  $c.find(".ri-probe, .ri-seq").prop("hidden", role === 0);
  $c.find(".ri-zs").prop("hidden", role !== 1);
  $c.find(".ri-idf").prop("hidden", role !== 1 && role !== 3); // chip model via the ROM loader: TI BSL / Espressif ROM (ZBOSS)
  $c.find(".ri-probe button, .ri-seq button").prop(disbl, unsaved);
  $c.find(".ri-probe, .ri-seq").attr("title", unsaved ? i18next.t("p.uart.rc.nsv") : null);
  radioResult(n, null); // a role change clears the last button result
  if (role !== 0) {
    if (unsaved) radioPlaceholder(n);
    else if (radioLast[n] && radioLast[n].roleId === role) radioRender(n, radioLast[n]);
    else radioLoad(n);
  } else if (!unsaved) radioLoad(n); // raw (router / RCP image): only the radio firmware card uses it
  setTimeout(relayoutMasonry, 0);
}

function radioPlaceholder(n) {
  $("#ri" + n + "model").text(i18next.t("p.uart.rc.svid"));
  ["fw", "proto", "ieee", "upd"].forEach((k) => $("#ri" + n + k).text("—"));
}

function radioAfterSave() {
  [1, 2].forEach((n) => {
    radioSavedRole[n] = radioCurRole(n);
    radioLast[n] = null;
    radioApplyRole(n, radioSavedRole[n]);
    if (radioSavedRole[n] !== 0) setTimeout(() => radioLoad(n), 600);
  });
}

// Short result line under the buttons: empty on load, set only by a button press (null clears).
function radioResult(n, cls, text) {
  const $r = $("#ri" + n + "res").removeClass("text-danger text-success text-muted");
  if (!cls) return $r.text("");
  $r.addClass(cls).text(text);
  setTimeout(relayoutMasonry, 0);
}

// ---- manual control lines (RST/BSL) of each UART: /api?param=pinState, cmd=20, live levels via SSE ----
const _bJ = (r) => (typeof r === "string" ? JSON.parse(r) : r);

function pinRender(n, d) {
  if (!d) return;
  let any = false;
  ["rst", "bsl"].forEach((l) => {
    const p = d[l];
    $("#pin" + n + l).prop("hidden", !p);
    if (!p) return;
    any = true;
    $("#pin" + n + l + "Gpio").text("GPIO" + p.pin);
    if (!pinQ[n] || !pinQ[n].length) pinLevel(n, l, p.level, p.active);
  });
  $("#pin" + n + "box").prop("hidden", !any);
  pinBusy(n, d.busy);
  setTimeout(relayoutMasonry, 0);
}

function pinLevel(n, l, level, active) {
  const hi = level == 1;
  $("#pin" + n + l + "Dot").toggleClass("pin-h", hi).toggleClass("pin-l", !hi);
  const act = active === undefined ? 0 : active; // all supported boards: active low
  $("#pin" + n + l + "Lvl")
    .text(hi ? "H" : "L")
    .attr("title", i18next.t(level == act ? "p.uart.rc.act" : "p.uart.rc.idle"));
  const $sw = $("#pin" + n + l + "Sw");
  if (!$sw.is(":focus")) $sw.prop("checked", hi);
}

function pinBusy(n, busy) {
  $("#radioCard" + n + " .pin-sw").prop(disbl, !!busy);
}

// steady state from the 1 s SSE root tick; ignored while a transition replay runs
const pinSteady = {};
function pinLive(property, v) {
  const n = parseInt(property[1], 10);
  if (property.endsWith("pinBusy")) return pinBusy(n, v);
  const l = property.substr(2, 3);
  pinSteady[n + l] = v;
  if (!pinQ[n] || !pinQ[n].length) pinLevel(n, l, v);
}

// SSE "pins": every line transition [[uart, "rst"|"bsl", level, ms], ...]. Replayed in order per UART, each level
// shown for at least PIN_MIN_MS (real pulses can be 50 ms, shorter than a human can see).
const PIN_MIN_MS = 200;
const pinQ = {};
function pinTrace(list) {
  (list || []).forEach((t) => {
    const n = t[0];
    if (!$("#pin" + n + t[1]).length) return;
    (pinQ[n] = pinQ[n] || []).push(t);
    if (pinQ[n].length === 1) pinPlay(n);
  });
}

function pinPlay(n) {
  const q = pinQ[n];
  if (!q || !q.length) return;
  const t = q[0];
  pinLevel(n, t[1], t[2]);
  const next = q[1];
  const gap = next ? Math.min(Math.max(next[3] - t[3], PIN_MIN_MS), 600) : PIN_MIN_MS;
  setTimeout(() => {
    q.shift();
    if (q.length) return pinPlay(n);
    ["rst", "bsl"].forEach((l) => {
      if (pinSteady[n + l] !== undefined && $("#pin" + n + l + "Lvl").text() !== (pinSteady[n + l] == 1 ? "H" : "L")) pinLoad(n);
    });
  }, gap);
}

function pinLoad(n) {
  $.get(apiParamUrl + "pinState&uart=" + n).done((r) => pinRender(n, _bJ(r)));
}

function pinSet(n, l, el) {
  const level = el.checked ? 1 : 0;
  $.get(apiCmdUrl + api.commands.CMD_UART_PIN + "&uart=" + n + "&pin=" + l + "&level=" + level)
    .done((r) => pinRender(n, _bJ(r)))
    .fail((x) => {
      el.checked = !el.checked;
      radioResult(n, "text-danger", x.status === 409 ? i18next.t("p.uart.rc.pbusy") : i18next.t("c.err"));
    });
}

function radioAge(d) {
  if (!d.updated) return d.reason === "timeout" ? i18next.t("p.uart.rc.nd") : "—";
  if (d.fromBoot) return i18next.t("p.uart.rc.boot") + " · " + i18next.t("p.uart.rc.ago", { s: d.age || 0 });
  return i18next.t("p.uart.rc.ago", { s: d.age || 0 });
}

// i18next may still be loading when the first radioInfo answer arrives: re-render once it is ready
function radioI18nHook() {
  if (radioI18nHooked || typeof i18next === "undefined" || typeof i18next.on !== "function") return;
  radioI18nHooked = true;
  const again = () => Object.keys(radioLast).forEach((k) => radioLast[k] && radioRender(+k, radioLast[k]));
  i18next.on("loaded", again);
  i18next.on("languageChanged", again);
  i18next.on("initialized", again);
}

// Identity block (persistent data). The result line under the buttons is NOT touched here.
function radioRender(n, d) {
  radioI18nHook();
  if (!d) return;
  radioLast[n] = d;
  if (typeof radioFwRender === "function") radioFwRender(n, d); // radio firmware card (radiofw.js)
  if (typeof radioScanRender === "function") radioScanRender(n, d); // channel scan card (radioscan.js)
  if (typeof radioOpsRender === "function") radioOpsRender(n); // radio tools card (radioops.js)
  if (d.role === "raw") return;
  if (radioUnsaved(n)) return radioPlaceholder(n);
  const dash = (v) => (v === undefined || v === null || v === "" ? "—" : v);
  let model = d.model && d.model !== "unknown" ? d.model : i18next.t("p.uart.rc.unk");
  if (d.role === "ezsp" && d.board) model = (d.series || (d.model && d.model !== "unknown" ? d.model : "")) ? model + " (" + d.board + ")" : d.board;
  $("#ri" + n + "model").text(model + (d.modelErr ? " (" + d.modelErr + ")" : ""));
  $("#ri" + n + "fw").text(dash(d.fw));
  let proto = dash(d.proto);
  if (d.role === "zstack" && d.proto) proto = "ZNP " + d.proto + " · product " + d.product + " · transport " + d.transport;
  if (d.role === "ezsp" && d.proto) proto = d.proto + " · stack type " + d.stackType;
  $("#ri" + n + "proto").text(proto);
  $("#ri" + n + "ieee").text(dash(d.ieee));
  $("#ri" + n + "upd").text(radioAge(d));
  setTimeout(relayoutMasonry, 0);
}

// Result text of a radioInfo answer (only used after a button press).
function radioResultOf(n, d) {
  if (d.busy) return radioResult(n, "text-muted", i18next.t("p.uart.rc.wait"));
  if (d.ok) return radioResult(n, "text-success", i18next.t("c.ok") + (d.rtt ? " · " + d.rtt + " ms" : ""));
  const why = d.reason === "busy" ? i18next.t("p.uart.rc.busy") : d.reason === "off" ? i18next.t("c.nc") : i18next.t("p.uart.rc.nd");
  radioResult(n, "text-danger", why);
}

const radioLocalTry = {};
const radioWaitRes = {}; // a pressed button waits for a background job (Identify): report when it is done
function radioLoad(n, extra) {
  return $.get(apiParamUrl + "radioInfo&uart=" + n + (extra || "")).done((r) => {
    const d = _bJ(r);
    radioRender(n, d);
    // local coordinator restarting (after a radio flash or a role change): no event follows, read again until it answers
    const wait = d.local && !d.valid && d.role !== "raw" && (radioLocalTry[n] = (radioLocalTry[n] || 0) + 1) <= 40;
    if (d.valid) radioLocalTry[n] = 0;
    if (d.busy || wait) radioPoll(n);
    else if (radioWaitRes[n]) {
      radioWaitRes[n] = false;
      radioResultOf(n, d);
    }
  });
}

// background job (boot fill, role change, Identify chip): poll the cache until it is done
function radioPoll(n) {
  clearTimeout(radioPollTmr[n]);
  radioPollTmr[n] = setTimeout(() => {
    if ($("#radioCard" + n).length) radioLoad(n);
  }, 1500);
}

function radioProbe(n, what, btn) {
  const $btn = $(btn).prop(disbl, true);
  radioLoad(n, "&refresh=1")
    .done((r) => radioResultOf(n, _bJ(r)))
    .fail(() => radioResult(n, "text-danger", i18next.t("c.err")))
    .always(() => $btn.prop(disbl, false));
}

function radioIdentify(n, btn) {
  if (!confirm(i18next.t("p.uart.rc.idc"))) return;
  const $btn = $(btn).prop(disbl, true);
  $.get(apiParamUrl + "radioInfo&uart=" + n + "&identify=1")
    .done((r) => {
      const d = _bJ(r);
      if (!d.ok) return radioResult(n, "text-danger", d.reason === "busy" ? i18next.t("p.uart.rc.busy") : d.reason);
      radioResult(n, "text-muted", i18next.t("p.uart.rc.wait"));
      radioWaitRes[n] = true;
      radioPoll(n);
    })
    .fail(() => radioResult(n, "text-danger", i18next.t("c.err")))
    .always(() => $btn.prop(disbl, false));
}

// ---- shared "unsaved changes" marker for every form.saveParams (all pages, one piece of code) ----
// The marker sits next to the form's Save button. A field's baseline is its value when the user first touches it
// (pointer/focus/key, so values filled in after the API answer are already there) or the snapshot taken after the page
// data fill; reverting every touched field to its baseline clears the marker. Reset after a successful save.
const dirtyState = new WeakMap();

function dirtyVal(el) {
  if (el.type === "checkbox" || el.type === "radio") return el.checked ? "1" : "0";
  const v = $(el).val();
  return Array.isArray(v) ? v.join("\u0001") : v == null ? "" : String(v);
}

function dirtyCtl(t) {
  if (!t || !t.closest) return null;
  if (t.matches("input,select,textarea")) return t;
  const lab = t.closest("label");
  return lab && lab.control ? lab.control : null;
}

function dirtyGet(form) {
  let st = dirtyState.get(form);
  if (!st) {
    st = { snap: new Map(), base: new Map(), touched: new Set() };
    dirtyState.set(form, st);
  }
  return st;
}

function dirtySubmitBtn(form) {
  return form.querySelector("[type=submit]") || (form.id ? document.querySelector('[type=submit][form="' + form.id + '"]') : null);
}

function dirtyMark(form) {
  let m = form._dirtyMark;
  if (m && document.contains(m)) return m;
  const btn = dirtySubmitBtn(form);
  if (!btn) return null;
  m = document.createElement("span");
  m.className = "unsaved-mark text-warning small ms-3";
  m.hidden = true;
  m.innerHTML = '<span class="unsaved-dot"></span> <span data-i18n="c.unsaved">' + i18next.t("c.unsaved") + "</span>";
  btn.insertAdjacentElement("afterend", m);
  if (btn.parentElement) btn.parentElement.classList.add("align-items-center");
  form._dirtyMark = m;
  return m;
}

// (re)baseline after the page values are filled
function dirtyInit() {
  document.querySelectorAll("form.saveParams").forEach((form) => {
    const st = dirtyGet(form);
    st.snap.clear();
    st.base.clear();
    st.touched.clear();
    Array.from(form.elements).forEach((el) => {
      if (el.name || el.id) st.snap.set(el, dirtyVal(el));
    });
    const m = dirtyMark(form);
    if (m) m.hidden = true;
    form.removeAttribute("data-dirty");
  });
}

function dirtyReset(form) {
  const st = dirtyGet(form);
  st.base.clear();
  st.touched.clear();
  Array.from(form.elements).forEach((el) => st.snap.set(el, dirtyVal(el)));
  dirtyUpdate(form);
}

function dirtyUpdate(form) {
  const st = dirtyGet(form);
  let dirty = false;
  st.touched.forEach((el) => {
    if (document.contains(el) && dirtyVal(el) !== st.base.get(el)) dirty = true;
  });
  form.toggleAttribute("data-dirty", dirty);
  const m = dirtyMark(form);
  if (m) m.hidden = !dirty;
}

function dirtyCapture(e) {
  const el = dirtyCtl(e.target);
  const form = el && el.form;
  if (!form || !form.classList.contains("saveParams")) return;
  const st = dirtyGet(form);
  if (!st.base.has(el)) st.base.set(el, st.touched.has(el) ? st.snap.get(el) : dirtyVal(el));
}

function dirtyChange(e) {
  const el = dirtyCtl(e.target);
  const form = el && el.form;
  if (!form || !form.classList.contains("saveParams")) return;
  const st = dirtyGet(form);
  if (!st.base.has(el)) st.base.set(el, st.snap.has(el) ? st.snap.get(el) : "");
  st.touched.add(el);
  dirtyUpdate(form);
}

["pointerdown", "focusin", "keydown"].forEach((ev) => document.addEventListener(ev, dirtyCapture, true));
["input", "change"].forEach((ev) => document.addEventListener(ev, dirtyChange, true));
document.addEventListener("reset", (e) => {
  if (e.target.classList && e.target.classList.contains("saveParams")) setTimeout(() => dirtyReset(e.target), 0);
});

function checkUartPorts() {
  const p1 = $("#uart1TcpPort").val();
  const p2 = $("#uart2TcpPort").val();
  const same = p1 !== "" && p2 !== "" && p1 == p2;
  $("#uartAlert").toggleClass(classHide, !same);
  $("form.saveParams button[type='submit']").prop("disabled", same);
}

// ---- Logs page: status poll + live SSE viewer ----
let logStatTmr;
let logSseSource;

function logStatRefresh() {
  fetch(apiParamUrl + "logStat")
    .then((response) => {
      if (!response.ok) throw new Error("logStat: " + response.status);
      return response.json();
    })
    .then((d) => {
      const udp = d && d.udp ? d.udp : {};
      const tcp = d && d.tcp ? d.tcp : {};
      const http = d && d.http ? d.http : {};
      const mqtt = d && d.mqtt ? d.mqtt : {};
      const sse = d && d.sse ? d.sse : {};
      const set = (id, value) => $("#" + id).text(value === undefined || value === null ? "-" : value);
      const ok = (o) => (o.conn === true || o.conn === 1 || o.ok ? i18next.t("c.ok") : i18next.t("c.disconn"));
      set("lgUdpSent", udp.sent);
      set("lgUdpDrop", udp.drop);
      $("#lgUdpErr").text(udp.err ? " (" + udp.err + ")" : "");
      set("lgTcpConn", tcp.conn === true || tcp.conn === 1 ? i18next.t("c.conn") : i18next.t("c.disconn"));
      set("lgHttp", ok(http));
      set("lgMqtt", ok(mqtt));
      set("lgSse", sse.clients);
      set("lgHeap", d && d.heapFree !== undefined ? Math.round(d.heapFree / 1024) + " KiB" : "-");
    })
    .catch(() => {})
    .finally(() => {
      logStatTmr = setTimeout(logStatRefresh, 2000);
    });
}

function logSseMsg(key) {
  const el = document.getElementById("lgSseMsg");
  if (el) el.textContent = key ? i18next.t(key) : "";
}

// viewer state badge: stopped (grey) / connecting (yellow) / live (green)
function logSseState(state) {
  const cls = { stopped: "bg-danger", conn: "bg-warning text-dark", live: "bg-success" };
  const txt = { stopped: "p.lg.stopped", conn: "p.lg.sseconn", live: "p.lg.live" };
  $("#lgSseState").removeClass("bg-danger bg-secondary bg-warning text-dark bg-success").addClass(cls[state]).text(i18next.t(txt[state]));
}

function logSseClear() {
  $("#lgSseView").empty();
}

function logSseStop() {
  if (logSseSource) {
    logSseSource.close();
    logSseSource = null;
  }
  $("#lgSseStart").prop(disbl, false);
  $("#lgSseStop").prop(disbl, true);
  logSseState("stopped");
  $("#lgSseView").removeClass("lg-live");
}

function logSseStart() {
  logSseStop();
  const view = document.getElementById("lgSseView");
  logSseMsg("");
  logSseState("conn");
  $("#lgSseStart").prop(disbl, true);
  $("#lgSseStop").prop(disbl, false);
  logSseSource = new EventSource("/log-stream");
  logSseSource.onopen = () => {
    logSseState("live");
    $(view).addClass("lg-live");
  };
  logSseSource.onerror = () => {
    logSseStop();
    logSseMsg("p.lg.sseoff"); // sink disabled (404), device gone or too many viewers
  };
  logSseSource.onmessage = (e) => {
    const line = document.createElement("div");
    line.className = "lg-" + e.data.charAt(0); // E / W / I / D / V like ESP_LOGx
    line.textContent = e.data;
    const stick = view.scrollTop + view.clientHeight >= view.scrollHeight - 20;
    view.appendChild(line);
    while (view.childElementCount > 300) view.removeChild(view.firstChild);
    if (stick) view.scrollTop = view.scrollHeight;
  };
}

window.addEventListener("beforeunload", () => {
  if (logSseSource) {
    logSseSource.close();
    logSseSource = null;
  }
  clearTimeout(logStatTmr);
});

// CSS class name for dark theme
const darkTheme = "dark-theme";

// Add dark theme change here
const darkThemeSetUp = () => {
  document.getElementById("toggleBtn").checked = getCurrentTheme() === "dark";
};

const getCurrentTheme = () => (document.body.classList.contains(darkTheme) ? "dark" : "light");

//   Get user's theme preference from local storage
const selectedTheme = localStorage.getItem("selected-theme");
if (selectedTheme === "dark") {
  document.body.classList.add(darkTheme);
  darkThemeSetUp();
}

const themeButton = document.getElementById("toggleBtn");
if (themeButton) themeButton.addEventListener("change", () => {
  document.body.classList.toggle(darkTheme);
  localStorage.setItem("selected-theme", getCurrentTheme());
  darkThemeSetUp();
});

// Languages (docs/I18N.md): the device keeps ONE language file and serves it as /json/lang.json: English in the FS image,
// replaced by the chosen language (Settings -> General, a device setting in NVS) that the firmware downloads from GitHub
// (main/i18n_dl.c). Headers: X-Lang (language of the file), X-Lang-Want (chosen), X-Lang-State (ok | wait | fail), X-Lang-Err.
// No switching in the browser. The file is remote data (a mirror can serve anything): i18nSanitize keeps strings only, the
// one tag <br>, no other < > and no ASCII quotes. Same list as main/i18n_logic.h
let languages = [
  { value: "en", text: "🇬🇧 English" },
  { value: "uk", text: "🇺🇦 Українська" },
  { value: "zh", text: "🇨🇳 中文" },
  { value: "es", text: "🇪🇸 Español" },
  { value: "pt", text: "🇵🇹 Português" },
  { value: "ru", text: "🇷🇺 Русский" },
  { value: "fr", text: "🇫🇷 Français" },
  { value: "de", text: "🇩🇪 Deutsch" },
  { value: "ja", text: "🇯🇵 日本語" },
  { value: "tr", text: "🇹🇷 Türkçe" },
  { value: "it", text: "🇮🇹 Italiano" },
  { value: "pl", text: "🇵🇱 Polski" },
  { value: "cz", text: "🇨🇿 Čeština" },
  { value: "hu", text: "🇭🇺 Magyar" },
];
const I18N_MAX = 400000; // bytes, as the firmware limit

// Texts go into innerHTML / jQuery .html() and into attributes: only the tag "<br>" stays, any other < > becomes ‹ ›,
// ASCII quotes become typographic ones (no way out of a quoted attribute). Strings and objects only, at most 16 levels,
// no prototype keys
const i18nText = (v) => v.replace(/<br>|[<>"']/g, (m) => ({ "<": "‹", ">": "›", '"': "”", "'": "’" })[m] || m);
function i18nSanitize(r, depth = 0) {
  const out = {};
  if (!r || typeof r !== "object" || Array.isArray(r) || depth > 16) return out;
  for (const k of Object.keys(r)) {
    if (k === "__proto__" || k === "constructor" || k === "prototype" || !/^[\w.\-]+$/.test(k)) continue;
    const v = r[k];
    if (typeof v === "string") out[k] = i18nText(v);
    else if (v && typeof v === "object" && !Array.isArray(v)) {
      const s = i18nSanitize(v, depth + 1);
      if (Object.keys(s).length) out[k] = s;
    }
  }
  return out;
}

// what the device serves -> {lang, want, state, err, data}
function i18nDevice() {
  return fetch("/json/lang.json", { cache: "no-store", credentials: "same-origin" })
    .then((x) => (x.ok ? x.text().then((t) => [x.headers, t]) : Promise.reject(x.status)))
    .then(([h, t]) => {
      const known = (v) => (languages.some((l) => l.value === v) ? v : "en");
      let raw = null;
      try {
        raw = t.length <= I18N_MAX ? JSON.parse(t) : null;
      } catch (e) {}
      return { lang: known(h.get("X-Lang")), want: known(h.get("X-Lang-Want") || h.get("X-Lang")), state: h.get("X-Lang-State") || "ok", err: h.get("X-Lang-Err") || "", data: i18nSanitize(raw) };
    })
    .catch((e) => (console.warn("i18n:", e), { lang: "en", want: "en", state: "fail", err: String(e), data: {} }));
}

var i18nLoaded = false; // the language file is in i18next (ble.js, ir.js wait for it too)
let i18nDev = { lang: "en", want: "en", state: "ok", err: "" };
let i18nPoll = 0;
// load what the device serves and show it; while the device is still downloading, look again every 3 s (up to 3 min)
function i18nApply(tries = 0) {
  clearTimeout(i18nPoll);
  return i18nDevice().then((d) => {
    const old = i18nDev.lang;
    i18nDev = d;
    if (old !== d.lang) i18next.removeResourceBundle(old, "translation");
    i18next.addResourceBundle(d.lang, "translation", d.data, true, true); // the one file replaces the texts
    changeLanguage(d.lang);
    if (!i18nLoaded) (i18nLoaded = true), i18next.emit("loaded", { [d.lang]: ["translation"] }); // toasts, BLE, IR pages wait for it
    if (d.state === "wait" && d.want !== d.lang && tries < 60) i18nPoll = setTimeout(() => i18nApply(tries + 1), 3000);
  });
}

const i18nCur = () => ((languages.find((l) => l.value === i18nDev.lang) || {}).text || i18nDev.lang).replace(/^\S+ /, "");
function i18nNotice() {
  const id = "i18nNotice";
  let n = document.getElementById(id);
  if (i18nDev.want === i18nDev.lang && i18nDev.state !== "fail") return n && n.remove();
  if (!n) {
    n = document.createElement("div");
    n.id = id;
    n.className = "alert alert-warning alert-dismissible small py-2 position-fixed bottom-0 end-0 m-3";
    n.style.zIndex = 1090;
    n.setAttribute("role", "status");
    const b = document.createElement("button");
    b.type = "button";
    b.className = "btn-close py-2";
    b.setAttribute("aria-label", "Close");
    b.onclick = () => n.remove();
    n.append(document.createElement("span"), b);
    document.body.appendChild(n);
  }
  const name = ((languages.find((l) => l.value === i18nDev.want) || {}).text || i18nDev.want).replace(/^\S+ /, "");
  n.firstChild.textContent =
    i18nDev.state === "fail"
      ? i18nDev.want === i18nDev.lang
        ? `Translations could not be loaded from the device (${i18nDev.err}).`
        : `The device could not download the language file (${name}${i18nDev.err ? ": " + i18nDev.err : ""}). Offline or blocked? See GitHub mirror in Settings. Showing ${i18nCur()}.`
      : `The device is downloading the language file (${name}). Showing ${i18nCur()} for now.`;
}

// Language selector: Settings -> General (general.html), saved with the page into the device settings
function langSelInit() {
  const s = document.getElementById("lang");
  if (!s || s.options.length) return;
  languages.forEach(({ text, value }) => s.add(new Option(text, value)));
  s.value = i18nDev.want;
  if (s.form) $(s.form).on("submit", () => setTimeout(() => i18nApply(), 1500)); // the device starts the download on save
}

function localize() {
  const elements = document.querySelectorAll("[data-i18n]");
  elements.forEach((element) => {
    const keys = element.getAttribute("data-i18n").split(";");
    keys.forEach((key) => {
      if (key.trim()) {
        if (key.includes("[")) {
          const parts = key.split("[");
          const attr = parts[1].slice(0, -1);
          const txt = i18next.t(parts[0]);
          const orig = element.getAttribute("data-bs-original-title");
          if (attr === "title" && orig !== null) {
            // Bootstrap already moved an earlier (possibly untranslated) title into data-bs-original-title and aria-label
            element.setAttribute("data-bs-original-title", txt);
            if (element.getAttribute("aria-label") === orig) element.setAttribute("aria-label", txt);
          } else {
            element.setAttribute(attr, txt);
          }
        } else {
          const inputChild = element.querySelector("input");
          if (inputChild) {
            while (element.firstChild !== inputChild) {
              element.removeChild(element.firstChild);
            }
            const textNode = document.createTextNode(i18next.t(key));
            element.insertBefore(textNode, inputChild);
          } else {
            element.textContent = i18next.t(key);
          }
        }
      }
    });
  });
}

i18next.init({ lng: "en", fallbackLng: false, load: "languageOnly", resources: {} }, function () {}); // texts: i18nApply

function updateLocalizedContent() {
  localizeTitle(window.location.pathname);
  localize();
}

function changeLanguage(lng) {
  i18next.changeLanguage(lng, () => {
    document.documentElement.lang = lng;
    updateLocalizedContent();
    $(document).trigger("xzg:lang"); // repaint JS-set texts painted before the language file arrived
    i18nNotice();
  });
}

function getURLParameter(sParam) {
  var sPageURL = window.location.search.substring(1);
  var sURLVariables = sPageURL.split("&");
  for (var i = 0; i < sURLVariables.length; i++) {
    var sParameterName = sURLVariables[i].split("=");
    if (sParameterName[0] == sParam) {
      return sParameterName[1];
    }
  }
}

// GET /status tells the device's current firmware apart: the loader answers JSON with "proto", the bridge JSON with "bridge",
// the app its page shell (or a login redirect). No answer = restarting.
function xzgWho() {
  const c = new AbortController();
  const t = setTimeout(() => c.abort(), 900); // a hanging request must not delay the next probe
  return fetch("/status", { cache: "no-store", redirect: "manual", signal: c.signal })
    .then((x) =>
      x.text().then((b) => {
        let j = null;
        try {
          j = JSON.parse(b);
        } catch (e) {}
        return j && j.proto ? "loader" : j && j.bridge ? "bridge" : "app";
      })
    )
    .catch(() => "down")
    .finally(() => clearTimeout(t));
}
// Follows a restart: polls until accept(who, wasDown) holds, then calls go(who). The old firmware keeps answering for a few
// seconds after the restart request, so "app" should only count once the device was down (wasDown). One probe per second:
// the page switches about a second after the device answers
function xzgFollow(accept, go, onWait) {
  let down = false;
  const t0 = Date.now();
  const step = () => {
    const ts = Date.now();
    xzgWho().then((w) => {
      if (w === "down") down = true;
      if (accept(w, down, Date.now() - t0)) return go(w);
      if (onWait) onWait(w);
      setTimeout(step, Math.max(0, 1000 - (Date.now() - ts)));
    });
  };
  setTimeout(step, 300);
}

// Manual upload: the app does not take images; it restarts into the loader whose page does the upload
function ldrHandoff() {
  if (!confirm(i18next.t("p.to.lq"))) return;
  $("#ldrUpload").prop(disbl, true);
  $("#ldrState").text(i18next.t("p.to.lw"));
  $.ajax({ url: "/app/boot?label=loader", method: "POST", headers: { "X-Confirm": "loader" } })
    .done((r) => xzgFollow((w) => w === "loader", () => location.replace("/#" + r.tok)))
    .fail((x) => {
      $("#ldrUpload").prop(disbl, false);
      $("#ldrState").text(i18next.t("p.to.lf") + ": " + (x.responseText || x.status));
    });
}

function sub_esp(t) {
  t = t.value.split("\\\\");
  "" != t
    ? ($("#updButton").removeAttr("disabled"), localStorage.setItem("beta_feedback", 0))
    : $("#updButton").prop(disbl, 1),
    (document.getElementById("file-input").innerHTML = "   " + t[t.length - 1]);
}


// Release list for the all-releases window: a file on the data branch `releases-list` (tools/release/releases_list.py,
// .github/workflows/releases_list.yml), read through raw.githubusercontent.com (and the GitHub mirror) instead of api.github.com
const RELEASES_URL = "https://raw.githubusercontent.com/xyzroe/XZG/releases-list/releases.json";
async function fetchReleaseData() {
  var t = await fetch(ghUrl(RELEASES_URL), { cache: "no-cache" });
  if (!t.ok) throw new Error("HTTP " + t.status + " " + t.statusText);
  var d = await t.json();
  if (!d || !Array.isArray(d.releases)) throw new Error("bad releases.json");
  return d.releases.map((r) => ({ tag_name: r.tag, published_at: r.date, prerelease: !!r.pre, body: r.body || "", assets: (r.assets || []).map((n) => ({ name: n })) }));
}


function handleClicks() {
  $("a.nav-link").click(function (e) {
    //handle navigation
    e.preventDefault();
    const url = $(this).attr("href");
    if (url == "/logout") {
      window.location = "/logout";
      return;
    }
    loadPage(url);
    if (isMobile()) sidenavAutoclose(true);
  });

  $(document).on("click", "#pageTabs button[data-href]", function () {
    loadPage($(this).attr("data-href"));
  });

  $("#logo").click(function () {
    $("#sidenav").toggleClass("sidenav-active");
  });

  $("#pageContent").click(function () {
    $("#sidenav").removeClass("sidenav-active");
  });

  $("#sidenav").click(function (e) {
    if (!$(e.target).closest(".ui_set").length) {
      $("#sidenav").removeClass("sidenav-active");
    }
  });

  $(document).on("click", "#ldrUpload", ldrHandoff);

  $(document).on("click", "#fwuReleases", () => modalConstructor("fetchGitReleases"));

  $(document).on("submit", "#upload_form_zb", (e) => e.preventDefault());

  var lastEscTime = 0;
  var doublePressInterval = 300;

  $(document).on("keydown", function (e) {
    if (e.keyCode === 27) {
      // 27 - Esc
      var currentTime = new Date().getTime();
      if (currentTime - lastEscTime < doublePressInterval) {
        closeModal();
        lastEscTime = 0;
      } else {
        lastEscTime = currentTime;
      }
    }
  });

  const clockButton = document.getElementById("clock"); // absent on the login page

  if (clockButton) clockButton.addEventListener("click", function () {
    const currentFormat = localStorage.getItem("clock_format_12h");
    const is12HourFormat = currentFormat === "true";
    localStorage.setItem("clock_format_12h", !is12HourFormat);
  });
}

function handleMsg() {
  if (getURLParameter("msg")) {
    let msg_txt = "";
    msg_id = parseInt(decodeURI(getURLParameter("msg")));
    switch (msg_id) {
      case 1:
        msg_txt = "p.lo.mnl";
        break;
      case 2:
        msg_txt = "p.lo.mwc";

        break;
      case 3:
        msg_txt = "p.lo.mlo";
        break;
    }
    document.getElementById("messageTxt").setAttribute("data-i18n", msg_txt);
  }
}

// ---------- Hardware page / board state ----------

async function fetchBoards() {
  const r = await fetch("/boards.json");
  if (!r.ok) throw new Error("boards.json: " + r.statusText);
  return (await r.json()).boards || [];
}

function boardToForm(b) {
  const e = b.eth || {};
  const m = b.misc || {};
  const u1 = b.uart1 || {};
  const u2 = b.uart2 || {};
  const v = (x) => (x === undefined ? -1 : x);
  return {
    boardName: b.name,
    boardVendor: b.vendor || "",
    boardLogo: b.logo || "",
    boardCss: b.css || "",
    ethPhy: e.phy || "None",
    ethAddr: v(e.addr),
    ethClk: e.clk || "0_IN", // unused without Ethernet, but the save takes only known names
    ethMdc: v(e.mdc),
    ethMdio: v(e.mdio),
    ethPwr: v(e.pwr),
    ethHost: e.host ?? 2,
    ethSclk: v(e.sclk),
    ethMosi: v(e.mosi),
    ethMiso: v(e.miso),
    ethCs: v(e.cs),
    ethInt: v(e.int),
    ethMhz: e.mhz ?? 20,
    mistBtn: v(m.btn),
    mistBtnPlr: m.btnPlr ?? 1,
    mistLedPwr: v(m.ledPwr),
    mistLedPwrPlr: m.ledPwrPlr ?? 1,
    mistLedMode: v(m.ledMode),
    mistLedModePlr: m.ledModePlr ?? 1,
    mistUartSel: v(m.uartSel),
    mistUartSelPlr: m.uartSelPlr ?? 1,
    oneWire: v(m.oneWire),
    irTx: v(m.irTx),
    irTxPlr: m.irTxPlr ?? 1,
    irRx: v(m.irRx),
    irRxPlr: m.irRxPlr ?? 0,
    "1uartRx": v(u1.rx),
    "1uartTx": v(u1.tx),
    "1uartRts": v(u1.rts),
    "1uartCts": v(u1.cts),
    "1uartRst": v(u1.rst),
    "1uartBsl": v(u1.bsl),
    "2uartRx": v(u2.rx),
    "2uartTx": v(u2.tx),
    "2uartRts": v(u2.rts),
    "2uartCts": v(u2.cts),
    "2uartRst": v(u2.rst),
    "2uartBsl": v(u2.bsl),
    "1uartRstPlr": u1.rstPlr ?? 0,
    "1uartBslPlr": u1.bslPlr ?? 0,
    "1uartRole": u1.role ?? 0,
    "2uartRstPlr": u2.rstPlr ?? 0,
    "2uartBslPlr": u2.bslPlr ?? 0,
    "2uartRole": u2.role ?? 0,
  };
}

function setFormValues(values) {
  for (const id in values) {
    const el = document.getElementById(id);
    if (el) el.value = values[id];
  }
  if (typeof updateOptions === "function") updateOptions();
}

function hardwarePageInit() {
  $.get(apiParamUrl + "hw", function (hw) {
    // gpio selects are filled asynchronously by makeGPIOs()
    hwForm = hw;
    if (gpiosReady) setFormValues(hw);
    const cand = hw.hwCand || [];
    if (hw.hwStatus == 2 || hw.hwStatus == 3) {
      let text = i18next.t(hw.hwStatus == 2 ? "p.hw.confirm" : "p.hw.manual");
      if (cand.length) text += "<br>" + i18next.t("p.hw.cand", { list: cand.join(", ") });
      $("#hwAlertText").html(text);
      $("#hwAlert").removeClass("d-none");
    }
    fetchBoards()
      .then((boards) => {
        const $sel = $("#boardSelect").empty();
        boards
          .slice()
          .sort((a, b) => (cand.includes(b.name) ? 1 : 0) - (cand.includes(a.name) ? 1 : 0))
          .forEach((b) => {
            const label = (cand.includes(b.name) ? "★ " : "") + b.name + (b.vendor ? " (" + b.vendor + ")" : "");
            $sel.append(new Option(label, b.name, false, b.name === hw.boardName));
          });
        $("#boardApply").on("click", function () {
          const b = boards.find((x) => x.name === $sel.val());
          if (b) setFormValues(boardToForm(b));
        });
      })
      .catch((e) => console.error(e));
  });
}

// Vendor logo/css and redirect to the hardware page while the board is not confirmed
function applyHwState() {
  if (onLogin) return;
  $.get(apiParamUrl + "hwState", function (st) {
    if (st.css) $("#vendorCss").attr("href", st.css).prop("disabled", false);
    if (st.logo) {
      $("#logo").attr("src", st.logo);
      $("link[rel='icon']").attr("href", st.logo);
    }
    if (st.attention && window.location.pathname !== api.pages.API_PAGE_HARDWARE.str) {
      loadPage(api.pages.API_PAGE_HARDWARE.str);
    }
  });
}

$(document).ready(applyHwState);

// Login (access.c): a 401 from any request sends the browser to the login form
(function () {
  const toLogin = () => {
    if (!window.location.pathname.startsWith("/login")) window.location.href = "/login";
  };
  if (window.jQuery) $(document).ajaxError((e, xhr) => xhr.status === 401 && toLogin());
  const origFetch = window.fetch;
  window.fetch = (...a) => origFetch(...a).then((r) => (r.status === 401 && toLogin(), r));
  $(function () {
    $(".curYear").text(new Date().getFullYear()); // footer: 2024-<this year>
    if (window.location.pathname.startsWith("/login") && /[?&]e=1/.test(window.location.search)) {
      setTimeout(() => $("#messageTxt").text(i18next.t("p.lo.mwc")), 600);
    }
  });
})();

// ---- device card (tools): update notice badge (root JSON updAvail / updLatest / fsStale) ----
const updNotice = { updAvail: false, updLatest: "", fsStale: false };
function updNoticeSet(key, val) {
  updNotice[key] = val;
  const text = updNotice.updAvail ? i18next.t("p.st.fu.a", { v: updNotice.updLatest }) : updNotice.fsStale ? i18next.t("p.st.fu.fs") : "";
  $("#updBadge").text(text);
  $("#updRow").prop("hidden", !text);
}

// ---- Tools page: firmware update from GitHub (/api?action=1&param=update, cmd 21 = check, 22 = install) ----
let fwuTimer = null;
let fwuRebooting = false;
let fwuLast = null; // last update state, for the repaint on xzg:lang
$(document).on("xzg:lang", () => fwuLast && $("#fwuCard").length && fwuRender(fwuLast));
const fwuSt = (s) => i18next.t("p.to.fu.st." + s, { defaultValue: s });
function fwuRender(u) {
  fwuLast = u;
  const busy = !["idle", "error"].includes(u.state);
  $("#fwuCur").text(u.current);
  $("#fwuLat").text(u.latest || "-");
  $("#fwuChk").text(u.checked ? new Date(u.checked * 1000).toLocaleString() : i18next.t("p.to.fu.never"));
  const dl = ["downloading_fw", "downloading_fs", "downloading_loader"].includes(u.state);
  $("#fwuVar").text(u.variant || "-");
  $("#fwuBarWrap").prop("hidden", !dl);
  $("#fwuBar").css("width", u.progress + "%").text(u.progress + "%");
  $("#fwuState").text(u.state === "error" ? "" : u.state !== "idle" ? fwuSt(u.state) : u.available ? i18next.t("p.to.fu.avail") : u.checked ? i18next.t("p.to.fu.uptd") : "");
  $("#fwuNotesTxt").text(u.notes || "").prop("hidden", !u.notes);
  $("#fwuNotes").prop("hidden", !u.url).attr("href", u.url || "#").attr("title", u.notes || "");
  $("#fwuErr").prop("hidden", !u.error).text(u.error ? i18next.t("p.to.fu.err") + ": " + u.error : "");
  $("#fwuFs").prop("hidden", !u.fsStale);
  $("#fwuCheck").prop(disbl, busy);
  $("#fwuInstall").prop(disbl, busy || !u.available).data("latest", u.latest);
  setTimeout(relayoutMasonry, 0);
}
function fwuPoll() {
  clearTimeout(fwuTimer);
  if (!$("#fwuCard").length) return; // left the page
  $.getJSON(apiParamUrl + "update")
    .done((u) => {
      fwuRender(u);
      if (u.state === "rebooting") return fwuFollow();
      fwuTimer = setTimeout(fwuPoll, ["idle", "error"].includes(u.state) ? 30000 : 1000);
    })
    .fail(() => {
      fwuTimer = setTimeout(fwuPoll, 30000);
    });
}
// The device restarts into the loader, which installs the release and starts the app again. Show the loader page (progress,
// errors, it returns to the app by itself); when the app is already back, open this page again (full load: login if needed)
function fwuFollow() {
  if (fwuRebooting) return;
  fwuRebooting = true;
  $("#fwuState").text(i18next.t("p.to.fu.rbt"));
  xzgFollow(
    (w, down) => w === "loader" || w === "bridge" || (w === "app" && down),
    (w) => location.replace(w === "app" ? location.pathname : "/")
  );
}
function fwuCmd(cmd) {
  $("#fwuCheck, #fwuInstall").prop(disbl, true);
  $.get(apiCmdUrl + cmd)
    .fail((x) => $("#fwuErr").prop("hidden", false).text(x.responseText || i18next.t("p.to.fu.fail")))
    .always(() => setTimeout(fwuPoll, 500));
}
// Install a release chosen in the releases list: the device checks that tag's manifest, then installs it
function fwuPick(tag) {
  if (!confirm(i18next.t("p.to.fu.conf", { v: tag }))) return;
  $("#fwuCheck, #fwuInstall, #fwuReleases").prop(disbl, true);
  $("#fwuErr").prop("hidden", true);
  $.get(apiCmdUrl + "21&tag=" + encodeURIComponent(tag))
    .fail((x) => $("#fwuErr").prop("hidden", false).text(x.responseText || i18next.t("p.to.fu.fail")))
    .done(() => {
      let tries = 0;
      const wait = () => {
        $.getJSON(apiParamUrl + "update").done((u) => {
          if (u.state === "checking" || (u.state === "idle" && u.tag !== tag && ++tries < 15)) return setTimeout(wait, 1000);
          fwuRender(u);
          if (u.state === "idle" && u.available && u.tag === tag) fwuCmd(22);
          else fwuPoll();
        });
      };
      setTimeout(wait, 700);
    });
}
function fwuInit() {
  fwuRebooting = false;
  $("#fwuCheck").on("click", () => fwuCmd(21));
  $("#fwuInstall").on("click", function () {
    if (confirm(i18next.t("p.to.fu.conf", { v: $(this).data("latest") }))) fwuCmd(22);
  });
  fwuPoll();
}
