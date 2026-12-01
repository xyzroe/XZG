const disbl = "disabled";
const chck = "checked";
const classHide = "visually-hidden";
var hostName = "XZG"; // page title suffix, replaced by the Device ID once known
// Empty = same origin. For the gulp dev server set localStorage.xzgDeviceIp = "http://<device-ip>"
const deviceIp = localStorage.getItem("xzgDeviceIp") || "";
const clearApiLink = "/api?action=";
const apiLink = deviceIp + clearApiLink;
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

const headerText = ".modal-title";
const headerBtnClose = ".modal-btn-close";
const modalBody = ".modal-body";
const modalBtns = ".modal-footer";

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
  API_PAGE_MT: { num: 11, str: "/mt", file: "mt.html.gz" },
  API_PAGE_BLE: { num: 12, str: "/ble", file: "ble.html.gz" },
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
    API_SEND_HEX: 6,
    API_WIFICONNECTSTAT: 7,
    API_CMD: 8,
    //API_FLASH_ZB: 11
  },
  pages: pages,
  commands: commands,
};

const IconsStatusCodes = {
  OK: 1,
  WARN: 2,
  ERROR: 3,
};

//let intervalIdUpdateRoot;
//let intervalTimeUpdateRoot;

let updateValues = {};

function applyScale(baseScale) {
  const switchScale = 0.8 + baseScale * 0.4; // 0.8 min > 1.2 max > 0.4 diff
  const selectScale = 0.7 + baseScale * 0.3; // 0.7 min > 1.0 max > 0.3 diff

  document.querySelectorAll('label[for="toggleBtn"]').forEach(function (element) {
    element.style.transform = `scale(${switchScale})`;
  });

  const langSelect = document.getElementById("langSel");
  if (langSelect) {
    langSelect.style.transform = `scale(${selectScale})`;
  }
}

function handleResize() {
  if (window.innerWidth <= 767) {
    applyScale(0.8);
    $(".ui_set").removeClass("hstack");
    $(".ui_set").addClass("vstack");
    $(".switch-container").css("margin-left", "");
    $("#pageName").hide();
  } else {
    applyScale(1.0);
    $(".ui_set").removeClass("vstack");
    $(".ui_set").addClass("hstack");
    $(".switch-container").css("margin-left", "0.3em");
    $("#pageName").show();
  }
}

window.addEventListener("resize", handleResize);
document.addEventListener("scroll", function () {
  var credits = document.getElementById("credits");
  if (window.innerHeight + window.scrollY >= document.body.offsetHeight) {
    credits.style.display = "block";
  } else {
    credits.style.display = "none";
  }
});

// ESP32 GPIO facts shown live in the pin lists
const GPIO_INPUT_ONLY = [34, 35, 36, 39]; // no output driver
const GPIO_NOTE = { 0: "strapping", 1: "console TX", 2: "strapping", 3: "console RX", 12: "strapping", 15: "strapping" };
const GPIO_IN_ROLES = /^(\duartRx|\duartCts|mistBtn)$/; // everything else drives the pin

function gpioRoleName(id) {
  const m = id.match(/^(\d)uart(\w+)$/);
  if (m) return `UART${m[1]} ${m[2].toUpperCase()}`;
  return id.replace(/^eth/, "ETH ").replace(/^mist/, "").replace(/([a-z])([A-Z])/g, "$1 $2");
}

// Marks pins in every list: input-only / strapping / console / used elsewhere, and flags a selected pin that cannot do its role
function gpioCapabilities(selects) {
  const usedBy = {};
  selects.forEach((sel) => {
    if (sel.id !== "ethClk" && sel.value !== "-1" && sel.value !== "") usedBy[sel.value] = gpioRoleName(sel.id);
  });
  let invalid = false;
  selects.forEach((sel) => {
    if (sel.id === "ethClk") return;
    const needsOut = !GPIO_IN_ROLES.test(sel.id);
    Array.from(sel.options).forEach((o) => {
      const pin = +o.value;
      if (o.value === "-1" || isNaN(pin)) return;
      const notes = [];
      if (GPIO_INPUT_ONLY.includes(pin)) notes.push("input only");
      if (GPIO_NOTE[pin]) notes.push(GPIO_NOTE[pin]);
      if (usedBy[o.value] && o.value !== sel.value) notes.push("used: " + usedBy[o.value]);
      o.textContent = notes.length ? `${pin} — ${notes.join(", ")}` : `${pin}`;
      if (needsOut && GPIO_INPUT_ONLY.includes(pin)) o.disabled = true; // cannot drive this role
    });
    const bad = needsOut && GPIO_INPUT_ONLY.includes(+sel.value);
    sel.classList.toggle("is-invalid", bad);
    sel.title = bad ? "GPIO " + sel.value + " is input-only: it cannot be used for " + gpioRoleName(sel.id) : "";
    invalid = invalid || bad;
  });
  $("form.saveParams button[type='submit']").prop(disbl, invalid);
}

function updateOptions() {
  const selects = document.querySelectorAll(".gpio-select");

  const selectedPins = new Set();

  console.log("Updating options...");
  // Собираем все выбранные значения (учитываем только часть до `_` для ethernet-clk)
  selects.forEach((select) => {
    if (select.value != "-1") {
      if (select.id === "ethClk") {
        if (select.value) {
          selectedPins.add(select.value.split("_")[0]); // Учитываем только часть до `_`
        }
      } else if (select.value) {
        selectedPins.add(select.value);
      }
    }
  });

  // Обновляем опции в каждом списке
  selects.forEach((select) => {
    const currentValue = select.value;

    // Удаляем все опции
    Array.from(select.options).forEach((option) => {
      if (select.id === "ethClk") {
        // Для ethernet-clk проверяем только часть до `_`
        const optionBaseValue = option.value.split("_")[0];
        if (option.value && selectedPins.has(optionBaseValue) && option.value !== currentValue) {
          option.disabled = true;
        } else {
          option.disabled = false;
        }
      } else {
        // Для остальных списков проверяем полное значение
        if (option.value && selectedPins.has(option.value) && option.value !== currentValue) {
          option.disabled = true;
        } else {
          option.disabled = false;
        }
      }
    });
  });

  gpioCapabilities(selects);
  disableEthPhy();
  toggleUartVisibility();

  initMasonry();
}

function toggleUartVisibility() {
  if (!document.getElementById("1uartBox")) return;
  // Получаем значения для UART1
  const uart1Rx = document.getElementById("1uartRx").value;
  const uart1Tx = document.getElementById("1uartTx").value;

  // Получаем значения для UART2
  const uart2Rx = document.getElementById("2uartRx").value;
  const uart2Tx = document.getElementById("2uartTx").value;

  // Логика для UART1
  const uartSet1 = document.getElementById("1uartBox");
  if (uart1Rx !== "-1" && uart1Tx !== "-1") {
    uartSet1.removeAttribute("hidden");
  } else {
    uartSet1.setAttribute("hidden", true);
  }

  // Логика для UART2
  const uartSet2 = document.getElementById("2uartBox");
  if (uart2Rx !== "-1" && uart2Tx !== "-1") {
    uartSet2.removeAttribute("hidden");
  } else {
    uartSet2.setAttribute("hidden", true);
  }
}

function makeGPIOs() {
  // Массив допустимых GPIO пинов для ESP32
  const validPins = [0, 1, 2, 3, 4, 5, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33, 34, 35, 36, 39];

  // Список режимов для ethernet-clk
  const ethernetClkModes = ["0_IN", "0_OUT", "16_OUT", "17_OUT"];

  setTimeout(() => {
    const selects = document.querySelectorAll(".gpio-select");

    // Заполняем выпадающие списки
    selects.forEach((select) => {
      // Очищаем текущие опции
      select.innerHTML = "";

      // Добавляем пустую опцию
      const emptyOption = document.createElement("option");
      emptyOption.value = -1;
      emptyOption.textContent = "None";
      select.appendChild(emptyOption);

      if (select.id === "ethClk") {
        // Заполняем ethernet-clk режимами
        ethernetClkModes.forEach((mode) => {
          const option = document.createElement("option");
          option.value = mode;
          option.textContent = mode;
          select.appendChild(option);
        });
      } else {
        // Заполняем остальные списки допустимыми пинами
        validPins.forEach((pin) => {
          const option = document.createElement("option");
          option.value = pin;
          option.textContent = `${pin}`;
          select.appendChild(option);
        });
      }

      //console.log(`Adding event listener to select: ${select.id}`);
      select.addEventListener("change", updateOptions);
    });

    // Инициализируем обновление опций
    updateOptions();

    const ethPhy = document.getElementById("ethPhy");
    if (ethPhy) {
      ethPhy.addEventListener("change", function () {
        disableEthPhy();
      });
    }
  }, 50);
}

document.addEventListener("DOMContentLoaded", function () {
  setTimeout(connectEvents, 300);
  const savedLang = localStorage.getItem("selected-lang");
  const browserLang = navigator.language ? navigator.language.substring(0, 2) : navigator.userLanguage;
  let preferredLang = savedLang || (languages.some((lang) => lang.value === browserLang) ? browserLang : "en"); // 'en' как fallback

  changeLanguage(preferredLang);

  //  setTimeout(makeGPIOs(), 200000);
});

function disableEthPhy() {
  //console.log("disableEthPhy");
  const ethPhy = document.getElementById("ethPhy");
  if (!ethPhy) return;
  const relatedFields = [
    document.getElementById("ethAddr"),
    document.getElementById("ethClk"),
    document.getElementById("ethMdc"),
    document.getElementById("ethMdio"),
    document.getElementById("ethPwr"),
  ];

  if (ethPhy.value === "None") {
    console.log("disableEthPhy: None");
    // Скрываем строки таблицы, содержащие связанные поля
    relatedFields.forEach((field) => {
      const parentRow = field.closest("tr");
      if (parentRow) {
        parentRow.style.display = "none"; // Скрываем строку
      }
    });
  } else {
    // Показываем строки таблицы, если выбран другой PHY Type
    relatedFields.forEach((field) => {
      const parentRow = field.closest("tr");
      if (parentRow) {
        parentRow.style.display = ""; // Показываем строку
      }
    });
  }
}

function identifyLed(event, element, led) {
  event.preventDefault();

  const offLed = "💡";
  const onLed = "⭕";
  let count = 0;
  let blinkingText = element.nextElementSibling;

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

  //const item = $(this);
  //const led = item.attr("data-led");

  console.log(led);
  //14&led=1&act=2"
  //let led = -1;
  /*if (event.target.href == "power") {
		led = 0;
	}
	else if (event.target.href == "mode") {
		led = 1;
	}
	if (led > -1) {*/
  $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_LED_ACT + "&act=3&led=" + led, function (data) {
    blinkingText.textContent = i18next.t("p.to.lb");
    toggleEmoji();
  }).fail(function () {
    alert(i18next.t("c.ercn"));
  });
}

$(document).ready(function () {
  //handle active nav
  $("a[href='" + document.location.pathname + "']")
    .parent()
    .addClass("nav-active"); //handle sidenav page selection on first load
  loadPage(document.location.pathname);

  if (isMobile()) {
    if (!(localStorage.getItem("shv_sdnv_frst_t") == 1)) {
      //show sidenav first time
      $("#sidenav").addClass("sidenav-active");
      localStorage.setItem("shv_sdnv_frst_t", 1);
      //setTimeout(() => { $("#sidenav").removeClass("sidenav-active"); }, 2000);
    }
    setupSwipeHandler();
    $("#pageContent").removeClass("container"); //no containers for mobile
  }

  handleResize();

  handleClicks();

  handleMsg();
});

function name(params) {}

function zbOta() {
  let file = $("#zbFirmware")[0].files[0];
  let reader = new FileReader();
  let text;
  let hex;
  reader.onload = function (e) {
    if (isHex(reader.result)) {
      console.log("Starting parse .hex file");
      text = reader.result;

      text.split("\n").forEach(function (line, index, arr) {
        if (index === arr.length - 1 && line === "") return;
        console.log("index:" + index);
        hex += text.slice(-(text.length - 9), -2).toUpperCase();
        let hexSize = hex.split(" ").length;
        $.get(apiLink + api.actions.API_SEND_HEX + "&hex=" + hex + "&size=" + hexSize, function (data) {});
      });
      console.log("hex len: " + hex.length);
      const hmax = 248;
      let pos = hmax;
      for (let index = 0; index < hex.length / hmax; index++) {
        console.log(hex.slice(pos, hmax));
        pos += hmax;
      }
    } else {
      alert("This file format not suported!");
    }
  };
  reader.readAsText(file);
}

function isHex(txt) {
  var regex = /[0-9A-Fa-f]{21}/g;
  return regex.test(txt);
}

function copyCode() {
  let textArea = $("#generatedFile");
  if (!navigator.clipboard) {
    textArea.focus();
    textArea.select();
    try {
      let successful = document.execCommand("copy");
      let msg = successful ? "successful" : "unsuccessful";
      console.log("Fallback: Copying text command was " + msg);
    } catch (err) {
      console.error("Fallback: Oops, unable to copy", err);
    }
  } else {
    navigator.clipboard.writeText(textArea.val()).then(
      function () {
        console.log("Async: Copying to clipboard was successful!");
      },
      function (err) {
        console.error("Async: Could not copy text: ", err);
      }
    );
  }
  $("#clipIco").attr("xlink:href", "/img/icons.svg#clipboard2-check");

  setTimeout(function () {
    $("#clipIco").attr("xlink:href", "/img/icons.svg#clipboard2");
  }, 3000);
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

function sendHex() {
  let hex = $("#sendHex").val().toUpperCase();
  let hexSize = hex.split(" ").length;
  $.get(apiLink + api.actions.API_SEND_HEX + "&hex=" + hex + "&size=" + hexSize, function (data) {
    $("#sendHex").val("");
  });
}

function setIconGlow(iconId, state, show = true) {
  const icon = document.getElementById(iconId);
  if (icon) {
    switch (state) {
      case IconsStatusCodes.ERROR:
        color = "#fc0500"; // danger
        break;
      case IconsStatusCodes.WARN:
        color = "#e9cf01"; // warn
        break;
      case IconsStatusCodes.OK:
        color = "#01b464"; // success
        break;
      default:
        color = "#000000"; // black
    }
    icon.style.filter = color
      ? `drop-shadow(0 0 1px ${color})
                                    drop-shadow(0 0 2px ${color})
                                    drop-shadow(0 0 4px ${color})`
      : "none";
    icon.style.backgroundColor = color ? color : "transparent";
    icon.style.border = color ? `2px solid ${color}` : "none";
    if (show) {
      icon.classList.remove(classHide);
    } else {
      icon.classList.add(classHide);
    }
  }
}

// MT page: spinner stays until the iframe has loaded (it is fetched through the device from the web)
let holdPreloader = false;
function mtReady() {
  holdPreloader = false;
  showPreloader(false);
}

function loadPage(url) {
  delete updateValues.zbRole;
  holdPreloader = url === api.pages.API_PAGE_MT.str;

  if (window.location.pathname !== url) {
    window.history.pushState("", document.title, url);
  }
  //console.log("[loadPage] url: " + url);

  /*if (url == "/") {
		$.get(apiLink + api.actions.API_GET_PARAM + "&param=refreshLogs", function (data) {
			if (parseInt(data) >= 1) {
				intervalTimeUpdateRoot = parseInt(data) * 1000;
			} else {
				intervalTimeUpdateRoot = 1000;
			}
		});
		//intervalIdUpdateRoot = setInterval(updateRoot, 1000);
		intervalIdUpdateRoot = setTimeout(updateRoot, intervalTimeUpdateRoot);
	}*/

  //else {
  //	clearInterval(intervalIdUpdateRoot);
  //}

  document.body.classList.toggle("mt-full", url === api.pages.API_PAGE_MT.str); // MT iframe: edge-to-edge

  switch (url) {
    case api.pages.API_PAGE_ROOT.str:
      apiGetPage(api.pages.API_PAGE_ROOT);
      break;
    case api.pages.API_PAGE_GENERAL.str:
      apiGetPage(api.pages.API_PAGE_GENERAL); //, () => {
      //if (!$("#usbMode").prop(chck)) {
      //	KeepWebDsbl(true);
      //}
      //});
      break;
    case api.pages.API_PAGE_MQTT.str:
      apiGetPage(api.pages.API_PAGE_MQTT);
      break;
    case api.pages.API_PAGE_VPN.str:
      apiGetPage(api.pages.API_PAGE_VPN);
      break;
    case api.pages.API_PAGE_BLE.str:
      apiGetPage(api.pages.API_PAGE_BLE, blePoll);
      break;
    case api.pages.API_PAGE_NETWORK.str:
      apiGetPage(api.pages.API_PAGE_NETWORK, () => {
        if ($("#ethEnbl").prop(chck)) {
          EthEnbl(false);
        } else {
          EthEnbl(true);
        }

        if ($("#ethDhcp").prop(chck)) {
          EthDhcpDsbl(false);
        } else {
          EthDhcpDsbl(true);
        }

        if ($("#wifiSsid").val().length > 1) {
          setTimeout(() => {
            $("#collapseWifiPass").collapse("show");
          }, 500);
        }
        /*$.get(apiLink + api.actions.API_GET_PARAM + "&param=coordMode", function (data) {
					if (parseInt(data) != 1) {//not in wifi mode
						$(".card").addClass("card-disabled");
						toastConstructor("wifiDisabled");
					}
				});*/

        if ($("#wifiEnbl").prop(chck)) {
          WifiEnbl(false);
        } else {
          WifiEnbl(true);
        }
        if ($("#wifiDhcp").prop(chck)) {
          WifiDhcpDsbl(false);
        } else {
          WifiDhcpDsbl(true);
        }
      });
      break;
    case api.pages.API_PAGE_MT.str:
      apiGetPage(api.pages.API_PAGE_MT);
      setTimeout(mtReady, 20000); // failsafe: the iframe (proxied from the web) normally hides the spinner in its onload
      break;
    case api.pages.API_PAGE_UARTS.str:
      apiGetPage(api.pages.API_PAGE_UARTS, () => {
        //generateConfig("z2m");
      });
      break;
    case api.pages.API_PAGE_SECURITY.str:
      apiGetPage(api.pages.API_PAGE_SECURITY, () => {
        if ($("#webAuth").prop(chck)) {
          SeqInputDsbl(false);
        }
        if ($("#fwEnabled").prop(chck)) {
          SeqInputDsblFw(false);
        }
      });
      break;
    case api.pages.API_PAGE_TOOLS.str:
      apiGetPage(api.pages.API_PAGE_TOOLS, () => { partsPageInit(); fbList(FB_ROOT); });
      break;
    case api.pages.API_PAGE_HARDWARE.str:
      apiGetPage(api.pages.API_PAGE_HARDWARE, hardwarePageInit);
      break;
    case api.pages.API_PAGE_LOGS.str:
      apiGetPage(api.pages.API_PAGE_LOGS, () => {
        logStatRefresh();
      });
      break;
    case api.pages.API_PAGE_UARTS.str:
      apiGetPage(api.pages.API_PAGE_UARTS, () => {
        //generateConfig("z2m");
        $("#uart1TcpPort, #uart2TcpPort").on("input", checkUartPorts);
        checkUartPorts(); // radio cards: see uart1Role/uart2Role in dataReplace
      });
      break;
    case api.pages.API_PAGE_ABOUT.str:
      apiGetPage(api.pages.API_PAGE_ABOUT);
      break;
    default:
      apiGetPage(api.pages.API_PAGE_ROOT);
      break;
  }
  if (url != api.pages.API_PAGE_NETWORK.str && $(".toast").hasClass("show")) {
    if ($("#toastBody").text().indexOf("Wi-Fi mode") > 0) {
      $(".toast").toast("hide");
    }
  }
}

function espReboot() {
  $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_ESP_RES);
}

function localizeTitle(url) {
  let page_title = "";
  //console.log(url);
  switch (url) {
    case api.pages.API_PAGE_ROOT.str:
      page_title = i18next.t("l.st");
      break;
    case api.pages.API_PAGE_GENERAL.str:
      page_title = i18next.t("l.ge");
      break;
    case api.pages.API_PAGE_NETWORK.str:
      page_title = i18next.t("l.ne");
      break;
    case api.pages.API_PAGE_UARTS.str:
      page_title = i18next.t("l.ua");
      break;
    case api.pages.API_PAGE_MQTT.str:
      page_title = i18next.t("l.mq");
      break;
    case api.pages.API_PAGE_VPN.str:
      page_title = i18next.t("l.vp");
      break;
    case api.pages.API_PAGE_BLE.str:
      page_title = i18next.t("l.bl");
      break;
    case api.pages.API_PAGE_SECURITY.str:
      page_title = i18next.t("l.se");
      break;
    case api.pages.API_PAGE_TOOLS.str:
      page_title = i18next.t("l.to");
      break;
    case api.pages.API_PAGE_ABOUT.str:
      page_title = i18next.t("l.ab");
      break;
    case api.pages.API_PAGE_HARDWARE.str:
      page_title = i18next.t("l.hw");
      break;
    case api.pages.API_PAGE_LOGS.str:
      page_title = i18next.t("l.lg");
      break;
    case api.pages.API_PAGE_MT.str:
      page_title = i18next.t("l.mt");
      break;
  }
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
      // .load(clearApiLink + api.actions.API_GET_PAGE + "&page=" + page.num, function (response, status, xhr) {
      if (status == "error") {
        const msg = "Page load error: ";
        console.log(msg + xhr.status + " " + xhr.statusText);
        //alert(msg + xhr.status + " " + xhr.statusText); //popup error
      } else {
        if (loader && !holdPreloader) {
          showPreloader(false);
        }
        if (xhr.getResponseHeader("Authentication") == "ok") $(".logoutLink").removeClass(classHide);
        $("#pageContent").fadeIn(animDuration);
        initMasonry();

        $("form.saveParams").on("submit", function (e) {
          e.preventDefault();
          //showWifiCreds();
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

          const btn = $("form.saveParams button[type='submit']");
          /*$(':disabled').each(function (e) {
					$(this).removeAttr('disabled');
				});*/
          spiner.appendTo(btn);
          spiner2.appendTo(btn);
          btn.prop("disabled", true);
          if (this.id === "uartCfg") {
            const p1 = $("#uart1TcpPort").val();
            const p2 = $("#uart2TcpPort").val();
            if (p1 && p2 && p1 == p2) {
              $("#uartAlert").removeClass(classHide);
              btn.prop("disabled", false);
              spiner.remove();
              spiner2.remove();
              return;
            }
            $("#uartAlert").addClass(classHide);
          }
          let data = $(this).serialize() + "&pageId=" + page.num; //add page num
          $(this)
            .find("input[type=checkbox]:not(:checked)")
            .each(function () {
              if (this.name) data += "&" + encodeURIComponent(this.name) + "=off";
            });
          const restartPages = [api.pages.API_PAGE_GENERAL.num, api.pages.API_PAGE_NETWORK.num, api.pages.API_PAGE_HARDWARE.num, api.pages.API_PAGE_MQTT.num, api.pages.API_PAGE_VPN.num, api.pages.API_PAGE_BLE.num];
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
            error: function () {
              alert(i18next.t("c.erss"));
            },
            complete: function () {
              spiner.remove();
              spiner2.remove();
              btn.prop("disabled", false);
            },
          });
        });
        $("button").click(function () {
          const btnFail = "btn-cmd-fail";
          const btnSuccess = "btn-cmd-success";

          const jbtn = $(this);
          const cmd = jbtn.attr("data-cmd");
          if (cmd) {
            spiner.appendTo(jbtn);
            //spiner2.appendTo(jbtn);
            jbtn.prop("disabled", true);
            const cmdUart = jbtn.attr("data-uart"); // per-UART radio lines (UARTs page)
            $.get(apiLink + api.actions.API_CMD + "&cmd=" + cmd + (cmdUart ? "&uart=" + cmdUart : ""), function (data) {
              if (cmdUart) radioResult(cmdUart, "text-success", jbtn.text().trim() + ": " + i18next.t("c.ok"));
              spiner.remove();
              jbtn.prop("disabled", false);
              statusOk.appendTo(jbtn);
              setTimeout(
                function (jbtn) {
                  statusOk.remove();
                  if (cmd == 3) {
                    modalConstructor("restartWait");
                  }
                },
                2000,
                jbtn
              );
            }).fail(function (x) {
              if (cmdUart) radioResult(cmdUart, "text-danger", jbtn.text().trim() + ": " + (x.status === 409 ? i18next.t("p.uart.rc.busy") : i18next.t("c.err")));
              spiner.remove();
              jbtn.prop("disabled", false);
              statusFail.appendTo(jbtn);
              setTimeout(
                function (jbtn) {
                  statusFail.remove();
                },
                2000,
                jbtn
              );
              //alert(i18next.t('c.ercn'));
            });
          }
        });

        makeGPIOs();

        let selectedTimeZone = null;

        fetch(apiLink + api.actions.API_GET_PAGE + "&page=" + page.num)
          .then((response) => {
            if (!response.ok) {
              throw new Error("Network response was not ok " + response.statusText);
            }
            return response.json(); // Предполагается, что данные в формате JSON
          })
          .then((data) => {
            console.log("Data loaded successfully:", data);
            const values = data;

            for (const property in values) {
              if (property === "timeZoneName") {
                selectedTimeZone = values[property];
                if ($("#timeZoneId option").length) {
                  $("#timeZoneId").val(selectedTimeZone);
                }
                continue;
              }
              if (property === "hwBtnIs") {
                //hwBtnIs
                continue;
              }
              if (property === "hwLedUsbIs") {
                if (values[property]) {
                  showDivById("ledsCard");
                  showDivById("modeLedBtn");
                }
                continue;
              }
              if (property === "hwLedPwrIs") {
                if (values[property]) {
                  showDivById("ledsCard");
                  showDivById("pwrLedBtn");
                }
                continue;
              }
            }
            dataReplace(values);
            if (page.num !== api.pages.API_PAGE_ROOT.num) dataReplace(updateValues, true); // live stat cards (UARTs, MQTT)
            setTimeout(dirtyInit, 0); // unsaved-changes baseline after the fill
          })
          .catch((error) => {
            console.error("There has been a problem with your fetch operation:", error);
          });

        updateLocalizedContent();

        $("[title]").each(function () {
          var title = $(this).attr("title");
          setTitleAndActivateTooltip(this, title);
        });

        if ($("#timeZoneId").length) {
          fetch(apiLink + api.actions.API_GET_PARAM + "&param=timeZones")
            .then((response) => response.json())
            .then((zones) => {
              const $dropdown = $("#timeZoneId");
              $dropdown.empty();
              zones.forEach((item) => {
                $dropdown.append(new Option(item, item));
              });
              if (selectedTimeZone) {
                $dropdown.val(selectedTimeZone);
              }
            })
            .catch((error) => console.error("zones load failed:", error));
        }

        if (typeof locCall == "function") locCall(); //callback
      }
    });
}

function showDivById(divId) {
  $("#" + divId).removeAttr("hidden");
  setTimeout(relayoutMasonry, 0);
}

function getReadableTime(beginTime) {
  //let currentTime = Date.now(); // Текущее время в миллисекундах
  let elapsedTime = beginTime; // Прошедшее время в миллисекундах

  let seconds = Math.floor(elapsedTime / 1000); // Конвертируем в секунды
  let minutes = Math.floor(seconds / 60); // Конвертируем в минуты
  let hours = Math.floor(minutes / 60); // Конвертируем в часы
  let days = Math.floor(hours / 24); // Конвертируем в дни

  seconds %= 60;
  minutes %= 60;
  hours %= 24;

  let readableTime =
    `${days} d ` +
    `${hours < 10 ? "0" : ""}${hours}:` +
    `${minutes < 10 ? "0" : ""}${minutes}:` +
    `${seconds < 10 ? "0" : ""}${seconds}`;

  return readableTime;
}

function setTitleAndActivateTooltip(element, newTitle) {
  if (element) {
    element.setAttribute("data-bs-original-title", newTitle);

    let tooltipInstance = bootstrap.Tooltip.getInstance(element);

    if (tooltipInstance) {
      tooltipInstance.update();
    } else {
      new bootstrap.Tooltip(element, {
        placement: "bottom",
        boundary: "viewport",
      });
    }
  }
}

function showCardDrawIcon(property, values) {
  if (property === "ethConn") {
    showDivById("ttEt");
    let status;

    if (values[property] === 1) {
      status = IconsStatusCodes.OK;
    } else {
      status = IconsStatusCodes.ERROR;
    }
    setIconGlow("ethIcon", status);
  }

  if (property === "apState") {
    showDivById("ttAp");
  }

  if (property === "wifiMode") {
    showDivById("ttWi");
  }

  if (property === "wifiConn") {
    let status = IconsStatusCodes.ERROR;

    const wifiMode = values.wifiMode;

    const wifiConn = values[property];

    if (wifiMode == 1) {
      if (wifiConn == 1) {
        status = IconsStatusCodes.OK;
      } else if (wifiConn == 2) {
        status = IconsStatusCodes.WARN;
      } else {
        status = IconsStatusCodes.ERROR;
      }
    } else if (wifiMode == 2) {
      if (wifiConn == 1) {
        status = IconsStatusCodes.OK;
      } else if (wifiConn == 2) {
        status = IconsStatusCodes.WARN;
      } else {
        status = IconsStatusCodes.ERROR;
      }
    }
    setIconGlow("wifiIcon", status);
  }

  if (property === "connectedSocketStatus") {
    let status;

    if (values[property] > 0) {
      status = IconsStatusCodes.OK;
    } else {
      status = IconsStatusCodes.ERROR;
    }

    setIconGlow("socketIcon", status);
  }

  if (property === "mqConnect") {
    showDivById("ttMq");
    let status;

    if (values[property] === 1) {
      status = IconsStatusCodes.OK;
    } else {
      status = IconsStatusCodes.WARN;
    }
    setIconGlow("mqttIcon", status);
  }

  if (property === "mqConnect") {
    showDivById("ttMq");
    let status;

    if (values[property]) {
      status = IconsStatusCodes.OK;
    } else {
      status = IconsStatusCodes.WARN;
    }
    setIconGlow("mqttIcon", status);
  }

  if (property === "wgInit") {
    showDivById("ttWg");
    let status;

    const wgInit = values[property];
    const wgConnect = values.wgConnect;

    if (wgInit === 1 && wgConnect === 1) {
      status = IconsStatusCodes.OK;
    } else if (wgInit === wgInit) {
      status = IconsStatusCodes.WARN;
    } else {
      status = IconsStatusCodes.ERROR;
    }
    setIconGlow("vpnIcon", status);
  }
}

function updateTooltips() {
  //console.log("updateTooltips");
  //title = i18next.t("p.st.zbc.scc");
  let valueToSet = "";
  if (updateValues.connectedSocketStatus > 0) {
    valueToSet = i18next.t("p.st.zbc.sccy", { count: updateValues.connectedSocketStatus });
  } else {
    valueToSet = i18next.t("p.st.zbc.sccn");
  }
  valueToSet = valueToSet + "<br><i>" + getReadableTime(updateValues.uptime - updateValues.connectedSocket) + "</i>";
  let element = document.getElementById("socketIcon");
  setTitleAndActivateTooltip(element, "<b>" + valueToSet + "</b>");

  if (updateValues.ethConn) {
    valueToSet = i18next.t("c.conn");
    valueToSet = valueToSet + "<br><i>" + updateValues.ethIp + "</i>";
  } else {
    valueToSet = i18next.t("c.disconn");
  }
  element = document.getElementById("ethIcon");
  setTitleAndActivateTooltip(element, "<b>" + valueToSet + "</b>");

  if (updateValues.wifiConn) {
    valueToSet = i18next.t("c.conn");
    valueToSet = valueToSet + "<br><i>" + updateValues.wifiIp + "</i>";
    valueToSet = valueToSet + "<br>" + updateValues.wifiSsid;
  } else {
    valueToSet = i18next.t("c.disconn");
  }
  element = document.getElementById("wifiIcon");
  setTitleAndActivateTooltip(element, "<b>" + valueToSet + "</b>");

  if (updateValues.mqConnect) {
    valueToSet = i18next.t("c.conn");
    valueToSet = valueToSet + "<br><i>" + updateValues.mqBroker + "</i>";
  } else {
    valueToSet = i18next.t("c.disconn");
  }
  element = document.getElementById("mqttIcon");
  setTitleAndActivateTooltip(element, "<b>" + valueToSet + "</b>");

  if (updateValues.wgConnect) {
    valueToSet = i18next.t("c.conn");
    //valueToSet = valueToSet + "<br><i>" + updateValues.wifiIp + "</i>";
  } else {
    valueToSet = i18next.t("c.disconn");
  }
  element = document.getElementById("vpnIcon");
  setTitleAndActivateTooltip(element, "<b>" + valueToSet + "</b>");

  valueToSet = i18next.t("p.st.dic.du");
  valueToSet = valueToSet + "<br><i>" + getReadableTime(updateValues.uptime) + "</i>";
  element = document.getElementById("clock");
  setTitleAndActivateTooltip(element, "<b>" + valueToSet + "</b>");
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
  //Object.assign(values, new_values);
  var clockButton = document.getElementById("clock");
  if (clockButton) {
    clockButton.textContent = extractTime(values.localTime);
  }

  for (const property in values) {
    showCardDrawIcon(property, values);
    let $elements = navOnly ? $("nav.navbar [id='" + property + "'], .live-stats [id='" + property + "']") : $("[id='" + property + "']");
    if (property == "zbRole") {
      if (values[property] == 1) {
        document.querySelectorAll(".zfs_coordinator").forEach((card) => card.classList.add("selected"));
      } else if (values[property] == 2) {
        document.querySelectorAll(".zfs_router").forEach((card) => card.classList.add("selected"));
      } else if (values[property] == 3) {
        document.querySelectorAll(".zfs_thread").forEach((card) => card.classList.add("selected"));
      }
    }
    if (property == "deviceId" && values[property]) {
      hostName = values[property];
    }
    if (property === "uart1On" || property === "uart2On") {
      $("#uart" + property[4] + "TcpPort").prop(disbl, !values[property]); // UART not configured -> no port
      $("#radioCard" + property[4]).prop("hidden", !values[property]); // radio card only for an enabled UART
      setTimeout(relayoutMasonry, 0);
    }
    if (property === "uart1Role" || property === "uart2Role") {
      const n = parseInt(property[4], 10); // page data arrives after the page callback
      radioSavedRole[n] = parseInt(values[property], 10) || 0;
      radioLast[n] = null;
      radioApplyRole(n, radioSavedRole[n]);
      pinLoad(n);
    }
    if (/^u[12](rst|bsl)Lvl$/.test(property) || /^u[12]pinBusy$/.test(property)) {
      pinLive(property, values[property]); // SSE root_update, ~1 s
    }
    if (property === "mqConnect") {
      showDivById("ttMq");
    }
    if (property == "ethIPv6") {
      showDivById("ethIPv6Row");
    }
    if (property == "u2cln") {
      showDivById("u2box"); // second UART bridge exists
    }
    if (property == "espUpdAvail" && values[property] == 1) {
      toastConstructor("espUpdAvail");
    }
    if (property == "rcpUpdAvail" && values[property] == 1) {
      toastConstructor("rcpUpdAvail");
    }
    if (property == "zbFwSaved" && values[property] == 1) {
      $('td[id="zigbeeFwRev"]').addClass("fst-italic");
    }
    if (property == "boardArray") {
      // && values[property].startsWith("Multi")) {
      modalConstructor("multiCfg", values[property]);
    }
    if (property == "no_eth" && values[property] == 1) {
      $("#ethCfg").hide();
    }
    //console.log($elements);
    $elements.map(function () {
      const elemType = $(this).prop("nodeName").toLowerCase();
      let valueToSet = values[property];

      const isIpValue = /^(?:[0-9]{1,3}\.){3}[0-9]{1,3}$/.test(valueToSet);
      const isMaskInPropertyName = property.toLowerCase().includes("mask");
      let asHtml = isIpValue && !isMaskInPropertyName;

      if (isIpValue && !isMaskInPropertyName) {
        valueToSet = '<a href="http://' + valueToSet + '">' + valueToSet + "</a>";
      }

      switch (property) {
        case "connectedSocketStatus": //clients
          if (valueToSet) {
            valueToSet = i18next.t("p.st.zbc.sccy", { count: valueToSet });
          } else {
            valueToSet = i18next.t("p.st.zbc.sccn");
          }
          break;
        case "espCpu":
          updateProgressBar("prgCpu", valueToSet, 0, 100);
          break;
        case "espHeapSize":
          updateProgressBar("prgHeap", values.espHeapUsed, 1, valueToSet);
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
        case "wifiRssi":
          updateProgressBar("prgRssi", valueToSet, -105, 0);
          valueToSet = valueToSet + " " + "dBm";
          break;
        case "connectedSocket": // socket time
          valueToSet = getReadableTime(values.uptime - valueToSet);
          break;
        case "mqConnectTime": // uptime (ms) of the MQTT connect, 0 = offline
          valueToSet = valueToSet > 0 ? getReadableTime(values.uptime - valueToSet) : "-";
          break;
        case "u1time":
        case "u2time": // uptime (ms) at which the first client connected, 0 = nobody
          valueToSet = valueToSet > 0 ? getReadableTime(values.uptime - valueToSet) : "-";
          break;
        case "uptime": // device uptime
          valueToSet = getReadableTime(valueToSet);
          break;
        case "ethSpd":
          if (valueToSet != "noConn") {
            valueToSet = valueToSet + " " + "Mbps";
          }
          break;

        case "phyType":
          switch (valueToSet) {
            case 0:
              valueToSet = "LAN8720";
              break;
            case 1:
              valueToSet = "TLK110";
              break;
            case 2:
              vvalueToSet = "DP83848";
              break;
            case 3:
              valueToSet = "IP101";
              break;
            case 3:
              valueToSet = "RTL8201";
              break;
            default:
              break;
          }
          break;
        case "clkMode":
          switch (valueToSet) {
            case 0:
              valueToSet = "0_IN";
              break;
            case 1:
              valueToSet = "0_OUT";
              break;
            case 2:
              valueToSet = "16_OUT";
              break;
            case 3:
              valueToSet = "17_OUT";
              break;
            default:
              break;
          }
          break;
        case "espFlashType":
          updateValues[property] = values[property];
          switch (valueToSet) {
            case 1:
              valueToSet = i18next.t("p.st.dic.efti");
              break;
            case 2:
              valueToSet = i18next.t("p.st.dic.efte");
              break;
          }
          break;
        case "operationalMode":
          updateValues[property] = values[property];
          switch (valueToSet) {
            case 0:
              valueToSet = i18next.t("p.st.zbc.opn");
              break;
            case 1:
              valueToSet = i18next.t("p.st.zbc.opu");
              break;
          }
          break;
        case "zbRole":
          updateValues[property] = values[property];
          switch (valueToSet) {
            case 1:
              valueToSet = i18next.t("p.st.zr.c");
              break;
            case 2:
              valueToSet = i18next.t("p.st.zr.r");
              break;
            case 2:
              valueToSet = i18next.t("p.st.zr.t");
              break;
            default:
              break;
          }
          break;
        case "ethDhcp":
        case "wifiDhcp":
          if (valueToSet) {
            valueToSet = i18next.t("c.en");
          } else {
            valueToSet = i18next.t("c.dis");
          }
          break;

        case "ethConn":
        case "wifiConn":
        case "mqConnect":
        case "wgConnect":
          if (valueToSet) {
            valueToSet = i18next.t("c.conn");
          } else {
            valueToSet = i18next.t("c.disconn");
          }

          break;

        case "apState":
          valueToSet = i18next.t(valueToSet == 2 ? "p.ne.apBr" : "p.ne.apOn");
          break;

        case "wifiMode":
          switch (valueToSet) {
            case 0: // Error
              valueToSet = i18next.t("c.err");
              break;
            case 1:
              valueToSet = i18next.t("p.st.wc.mcl");
              break;
            case 2:
              valueToSet = i18next.t("p.st.wc.map");
              break;
          }
          break;

        case "wifiConn": //rename to wifiStatus
          switch (valueToSet) {
            case 0: // Error
              valueToSet = i18next.t("c.err");
              break;
            case 1: // Connecting / Not Started
              valueToSet = i18next.t("c.connecting");
              break;
            case 2: // Connected / Started
              valueToSet = i18next.t("c.conn");
              break;
          }
          break;

        case "wgInit":
          if (valueToSet) {
            valueToSet = i18next.t("c.init");
          } else {
            valueToSet = i18next.t("c.err");
          }
          break;

        case "ethIPv6":
        case "wifiIPv6":
          {
            // RFC 5952 compressed form; link like IPv4 only when globally routable
            // (link-local fe80::/ULA fc00::/7 cannot be opened from a browser)
            const compressed = compressIPv6(valueToSet);
            $(this).attr("title", compressed);
            if (/^2/i.test(compressed) || /^3/i.test(compressed)) {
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
        //case "select":
        case "textarea":
          const type = $(this).prop("type").toLowerCase();
          if (elemType == "input" && (type == "checkbox" || type == "radio")) {
            $(this).prop(chck, values[property]);
          } else {
            console.log("set " + property + " to " + valueToSet);
            $(this).val(values[property]);
          }
          break;
        case "select":
          const selectElement = $(this);
          const options = selectElement.find("option");
          options.each(function () {
            if ($(this).val() == valueToSet) {
              $(this).prop("selected", true);
            } else {
              $(this).prop("selected", false);
            }
          });
          break;
        case "option":
          $(this).prop("selected", true);
          break;
        default:
          if (asHtml) {
            $(this).html(valueToSet);
          } else {
            $(this).text(valueToSet);
          }
          break;
      }
    });
  }
  if (!navOnly) applyDeps();
}

function tglPassView(button) {
  var passwordInput = button.previousElementSibling;
  var svgUseElement = button.querySelector("svg use");
  if (passwordInput.type === "password") {
    passwordInput.type = "text";
    svgUseElement.setAttribute("xlink:href", "/img/icons.svg#eye-slash-fill");
  } else {
    passwordInput.type = "password";
    svgUseElement.setAttribute("xlink:href", "/img/icons.svg#eye-fill");
  }
}

function showPreloader(state) {
  if (state) {
    $("#xzgPreloader").removeClass(classHide);
  } else {
    $("#xzgPreloader").addClass(classHide);
  }
}

function toastConstructor(params, text) {
  $("#toastButtons").html("");
  $("#toastHeaderText").text("");
  $("#toastBody").text("");
  switch (params) {
    case "espUpdAvail":
      $("#toastHeaderText").text(i18next.t("ts.esp.upd.tt"));
      $("#toastBody").text(i18next.t("ts.esp.upd.msg"));
      //$("#toastBody").text(text);
      /*$('<button>', {
				type: "button",
				"class": "btn btn-outline-danger",
				text: i18next.t("c.drm"),
				click: function () {
					$('.toast').toast('hide');
					localStorage.setItem('update_notify', 1);
				}
			}).appendTo("#toastButtons");*/
      $("<button>", {
        type: "button",
        class: "btn btn-warning",
        text: i18next.t("c.more"),
        click: function () {
          $(".toast").toast("hide");
          modalConstructor("fetchGitReleases");
        },
      }).appendTo("#toastButtons");
      $("<button>", {
        type: "button",
        class: "btn btn-outline-success",
        text: i18next.t("c.ltr"),
        click: function () {
          $(".toast").toast("hide");
        },
      }).appendTo("#toastButtons");
      break;
    case "rcpUpdAvail":
      $("#toastHeaderText").text(i18next.t("ts.zb.upd.tt"));
      $("#toastBody").text(i18next.t("ts.zb.upd.msg"));
      /*$('<button>', {
				type: "button",
				"class": "btn btn-outline-danger",
				text: i18next.t("c.drm"),
				click: function () {
					$('.toast').toast('hide');
					localStorage.setItem('update_notify_zb', 1);
				}
			}).appendTo("#toastButtons");*/
      $("<button>", {
        type: "button",
        class: "btn btn-warning",
        text: i18next.t("c.more"),
        click: function () {
          $(".toast").toast("hide");
          modalConstructor("flashZB");
        },
      }).appendTo("#toastButtons");
      $("<button>", {
        type: "button",
        class: "btn btn-outline-success",
        text: i18next.t("c.ltr"),
        click: function () {
          $(".toast").toast("hide");
        },
      }).appendTo("#toastButtons");
      break;
    case "espBetaFb":
      $("#toastHeaderText").text(i18next.t("ts.esp.beta.tt"));
      $("#toastBody").text(i18next.t("ts.esp.beta.msg"));
      $("<button>", {
        type: "button",
        class: "btn btn-warning",
        text: i18next.t("ts.esp.beta.cnt"),
        click: function () {
          var url = "https://t.me/xzg_fw";
          window.open(url, "_blank");
        },
      }).appendTo("#toastButtons");
      $("<button>", {
        type: "button",
        class: "btn btn-outline-primary",
        text: i18next.t("c.cl"),
        click: function () {
          $(".toast").toast("hide");
          localStorage.setItem("beta_feedback", 1);
        },
      }).appendTo("#toastButtons");
      break;
    case "anyNetEnbl":
      $("#toastHeaderText").text(i18next.t("ts.esp.ane.tt"));
      $("#toastBody").text(i18next.t("ts.esp.ane.msg"));
      $("<button>", {
        type: "button",
        class: "btn btn-outline-primary",
        text: i18next.t("c.cl"),
        click: function () {
          $(".toast").toast("hide");
        },
      }).appendTo("#toastButtons");
      break;
    case "noZbFw":
      $("#toastHeaderText").text(i18next.t("ts.zb.nzfa.tt"));
      $("#toastBody").text(text);
      $("<button>", {
        type: "button",
        class: "btn btn-outline-primary",
        text: i18next.t("c.cl"),
        click: function () {
          $(".toast").toast("hide");
        },
      }).appendTo("#toastButtons");
      setTimeout(function () {
        $(".toast").toast("hide");
      }, 10000);
      break;
    default:
      break;
  }
  $(".toast").toast("show");
}

function closeModal() {
  $("#modal").modal("hide");
}

function restartWait() {
  setTimeout(function () {
    modalConstructor("restartWait");
    //console.log("[restartWait] start");
  }, 1000);
}

function extractVersionFromReleaseTag(url) {
  const regex = /\/releases\/download\/([\d.]+)\//;
  const match = url.match(regex);
  if (match) {
    return match[1];
  } else {
    return null;
  }
}

function espFlashGitWait(params) {
  //ESPfwStartEvents();

  setTimeout(function () {
    if (typeof params !== "undefined" && params !== null && typeof params.link !== "undefined") {
      let version = extractVersionFromReleaseTag(params.link);
      $.get(
        apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_ESP_UPD_URL + "&url=" + params.link,
        function (data) {}
      );
      $("#bar").html(i18next.t("md.esp.fu.vgds", { ver: version }));
    } else {
      $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_ESP_UPD_URL + "&type=ota", function (data) {});
      $("#bar").html(i18next.t("md.esp.fu.lgds"));
    }
    console.log("[git_flash] start");
  }, 500);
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
  if (window.location.pathname.startsWith("/login")) {
    return;
  }

  if (retryCount >= maxRetries) {
    console.log(i18next.t("c.cerp"));
    alert(i18next.t("c.cerp"));
    return;
  }

  
  sourceEvents = new EventSource(deviceIp + "/events", { withCredentials: false, timeout: 200 });
  console.log("Events try to open");

  sourceEvents.addEventListener(
    "open",
    function (e) {
      console.log("Events Connected");
      console.log("Retry count: " + retryCount);
      console.log("open msg: " + e.data);
      //callback(true);
      retryCount = 0;
    },
    false
  );

  sourceEvents.addEventListener(
    "error",
    function (e) {
      if (e.target.readyState != EventSource.OPEN) {
        console.log("Events Err. Reconnecting...");
        retryCount++;
        setTimeout(function () {
          sourceEvents.close();
          connectEvents(); //callback);
        }, 250);
      }
    },
    false
  );

  sourceEvents.addEventListener("pins", function (e) {
    try {
      pinTrace(JSON.parse(e.data)); // every RST/BSL transition (UARTs page)
    } catch (err) {}
  });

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
      //console.log(e.data);
      $("#zbFlshPgsTxt").html(i18next.t("md.esp.fu.prgs", { per: e.data }));
      $("#zbFlshPrgs").css("width", e.data + "%");
    },
    false
  );

  sourceEvents.addEventListener(
    "zb.fi",
    function (e) {
      let data = e.data.replaceAll("`", "<br>");
      console.log(data);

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
      let fileName = fileFromUrl(e.data);
      if (fileName) {
        data = i18next.t("md.zg.fu.f", { file: fileName });
      } else {
        let ver = "Unknown";
        if (e.data != 0) {
          ver = e.data;
        }
        data = i18next.t("md.zg.fu.nv", { ver: ver });
        setTimeout(function () {
          //espReboot();
          restartWait();
        }, 1250);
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

          setTimeout(function () {
            //localStorage.setItem('update_notify', 0);
            restartWait();
          }, 1000);
        }, 500);
      }
    },
    false
  );
}
// (end of SSE client)

function fileFromUrl(url) {
  const urlParts = url.split("/");
  if (urlParts.length > 1) {
    return urlParts[urlParts.length - 1];
  }
  return null;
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

/*
function reconnectEvents() {
  if (sourceEvents) {
    sourceEvents.close();
    console.log("Connection closed by client, reconnecting...");
    setTimeout(function () {
      connectEvents();
    }, 100);
  } else {
    console.log("NO connection, reconnecting...");
    connectEvents();
  }
}*/

function startZbFlash(link) {
  $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_DNS_CHECK, function (data) {
    //reconnectEvents();

    $(modalBtns).html("");
    $(modalBody).html("");

    $("<div>", {
      text: i18next.t("md.esp.fu.wm"),
      class: "my-1 text-sm-center text-danger",
    }).appendTo(modalBody);

    let fileName = fileFromUrl(link);
    $("<div>", {
      text: fileName,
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
        $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_ZB_FLASH + "&url=" + link);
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
      if (sourceEvents) {
        flashButton.prop("disabled", false);
      } else {
        flashButton.prop("disabled", true);
      }
    }, 100);

    $(modal).on("hidden.bs.modal", function () {
      clearInterval(checkSourceEventsInterval);
    });
  });
}

function modalAddClose() {
  $("<button>", {
    type: "button",
    class: "btn btn-primary",
    text: i18next.t("c.cl"),
    click: function () {
      closeModal();
    },
  }).appendTo(modalBtns);
}

function modalAddCancel() {
  $("<button>", {
    type: "button",
    class: "btn btn-primary",
    text: i18next.t("c.cancel"),
    click: function () {
      closeModal();
    },
  }).appendTo(modalBtns);
}

function updateProgressBar(id, current, min, max) {
  var progressBar = document.getElementById(id);
  var width = ((current - min) / (max - min)) * 100;
  progressBar.style.width = width + "%";

  var cssVarColorOk = getComputedStyle(document.documentElement).getPropertyValue("--bs-success").trim();
  var cssVarColorWarn = getComputedStyle(document.documentElement).getPropertyValue("--bs-warning").trim();
  var cssVarColorErr = getComputedStyle(document.documentElement).getPropertyValue("--bs-danger").trim();

  var invert = false;
  if (id == "prgRssi") {
    invert = true;
  }

  if ((invert && width > 65) || (!invert && width < 50)) {
    progressBar.style.backgroundColor = cssVarColorOk;
  } else if ((invert && width > 30) || (!invert && width < 80)) {
    progressBar.style.backgroundColor = cssVarColorWarn;
  } else {
    progressBar.style.backgroundColor = cssVarColorErr;
  }

  //progressBar.setAttribute("aria-valuenow", current);
  //progressBar.textContent = width.toFixed(0) + '%';  // Отображаем проценты внутри прогресс бара
}

function findAllVersionsSorted(data, chip) {
  const categories = ["router", "coordinator", "thread"];
  const result = {};

  const chipMap = {
    CC2652P2_launchpad: "CC2652P2_launchpad",
    CC2652P2_other: "CC2652P2_other",
    CC2652P7: "CC2652P7",
    CC2652RB: "CC2652RB",
  };
  let deviceName = chipMap[chip];
  if (!deviceName) {
    //throw new Error("Unsupported chip type or deviceName not set.");
    console.error("error with ZB chip detect");
    deviceName = chip;
  }

  categories.forEach((category) => {
    if (data[category]) {
      Object.keys(data[category]).forEach((subCategory) => {
        if (subCategory.startsWith(deviceName)) {
          Object.keys(data[category][subCategory]).forEach((file) => {
            const fileInfo = data[category][subCategory][file];
            if (!result[category]) {
              result[category] = [];
            }
            result[category].push({
              file: file,
              ver: fileInfo.ver,
              link: fileInfo.link,
              notes: fileInfo.notes,
              baud: fileInfo.baud,
            });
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

  let descriptionDiv;

  if (file.notes.endsWith(".md")) {
    $.get(file.notes, function (data) {
      descriptionDiv = $("<div>", {
        id: uniqueId + "-description",
        class: "mt-2 release-description",
        html: marked.parse(data),
        style: "display: none;",
      }).appendTo(releaseBlock);
      $("<hr>").appendTo(releaseBlock);
    });
  } else {
    descriptionDiv = $("<div>", {
      id: uniqueId + "-description",
      class: "mt-2 release-description",
      html: marked.parse(file.notes),
      style: "display: none;",
    }).appendTo(releaseBlock);
    $("<hr>").appendTo(releaseBlock);
  }

  $(document).on("click", `#${uniqueId}-header`, function () {
    $(`#${uniqueId}-description`).toggle();
  });

  return releaseBlock;
}

function modalConstructor(type, params) {
  const headerText = ".modal-title";
  const headerBtnClose = ".modal-btn-close";
  const modalBody = ".modal-body";
  const modalBtns = ".modal-footer";
  //$(".modal").css("display", "");
  $(headerText).text("").css("color", "");
  //$(modalBody).text("").css("color", "");
  $(modalBody).empty().css({ color: "", maxHeight: "500px", overflowY: "auto" });

  $(modalBtns).html("");
  switch (type) {
    case "deviceSelect":
      $(headerText).text(i18next.t("md.esp.fu.tt"));
      $(modalBody).html(i18next.t("md.esp.fu.fri"));
      modalAddSpiner();

      fetchDevicesList()
        .then((t) => {
          console.log(t);
          modalConstructor("deviceGallery", {
            t,
          });
        })
        .catch((t) => {
          console.error("Failed to fetch release data:", t);
        });
      break;
    case "multiCfg":
      $(headerText).text(i18next.t("md.esp.mc.tt")).css("color", "yellow");
      $(modalBody).html(i18next.t("md.esp.mc.mi"));
      console.log(params);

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

      $("<button>", {
        type: "button",
        class: "btn btn-warning",
        text: i18next.t("c.sure"),
        click: function () {
          $(modalBtns).html("");
          modalAddSpiner();
          $(modalBody).html("");
          $("<div>", {
            id: "bar",
            text: i18next.t("md.esp.fu.wdm"),
            class: "mb-2 text-sm-center",
          }).appendTo(modalBody);
          const selectedBoard = selectElement.value;
          $.get(
            apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_BRD_NAME + "&board=" + selectedBoard,
            function () {
              console.log("board: " + selectedBoard);
              location.reload();
            }
          );
        },
      }).appendTo(modalBtns);

      modalAddCancel();
      break;
    case "flashESP":
      //$.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_DNS_CHECK);
      $(headerText).text(i18next.t("md.esp.fu.tt")).css("color", "red");
      let action = 0;
      if (params instanceof FormData) {
        console.log("FormData received:", params);
        action = 1;
        $(modalBody).html(i18next.t("md.esp.fu.lfm"));
      } else if (params && "link" in params && typeof params.link === "string" && /^https?:\/\/.*/.test(params.link)) {
        console.log("URL received:", params.link);
        action = 2;
        $(modalBody).html(i18next.t("md.esp.fu.gvm", { ver: params.ver }));
      } else {
        action = 3;
        console.log("Else ? received:", params);
        $(modalBody).html(i18next.t("md.esp.fu.glm"));
      }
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
          $(modalBtns).html("");
          modalAddSpiner();
          $(modalBody).html("");
          $("<div>", {
            id: "bar",
            text: i18next.t("md.esp.fu.wdm"),
            class: "mb-2 text-sm-center",
          }).appendTo(modalBody);
          $("<div>", {
            class: "progress",
            append: $("<div>", {
              class: "progress-bar progress-bar-striped progress-bar-animated",
              id: "prg",
              style: "width: 100%; background-color: var(--link-color);",
            }),
          }).appendTo(modalBody);
          if (action == 1) {
            $.ajax({
              url: "/update",
              type: "POST",
              data: params.get("update"),
              contentType: "application/octet-stream",
              processData: false,
              xhr: function () {
                return new window.XMLHttpRequest();
              },
              success: function (data, textStatus, jqXHR) {
                console.log("Success!");
              },
              error: function (jqXHR, textStatus, errorThrown) {
                console.log("Error:", errorThrown);
              },
            });
          } else if (action == 2) {
            espFlashGitWait(params);
          } else if (action == 3) {
            espFlashGitWait();
          }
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
          console.error("Failed to fetch release data:", t);
        });
      break;
    case "flashZBM":
      $(headerText).text(i18next.t("md.zb.ot")).css("color", "red");
      break;

    case "flashZB":
      $(headerText).text(i18next.t("md.zb.ot")).css("color", "red");

      $(modalBody).html(i18next.t("md.zb.rfm"));
      modalAddSpiner();

      $.get(zbFwInfoUrl)
        .then((data) => {
          const json = JSON.parse(data);
          return $.get(apiLink + api.actions.API_GET_PARAM + "&param=zbHwVer").then((chip) => {
            return findAllVersionsSorted(json, chip);
          });
        })
        .then((fw) => {
          $(modalBody).html("");
          $(modalBtns).html("");
          modalAddClose();

          if (fw.coordinator && fw.coordinator.length > 0) {
            fw.coordinator.forEach((file) => createReleaseBlock(file, 1).appendTo(".modal-body"));
          } else {
            $("<div>", { text: i18next.t("md.zb.ncf"), class: "alert alert-warning" }).appendTo(".modal-body");
          }

          if (fw.router && fw.router.length > 0) {
            fw.router.forEach((file) => createReleaseBlock(file, 2).appendTo(".modal-body"));
          } else {
            $("<div>", { text: i18next.t("md.zb.nrf"), class: "alert alert-warning" }).appendTo(".modal-body");
          }

          if (fw.thread && fw.thread.length > 0) {
            fw.thread.forEach((file) => createReleaseBlock(file, 3).appendTo(".modal-body"));
          } else {
            $("<div>", { text: i18next.t("md.zb.ntf"), class: "alert alert-warning" }).appendTo(".modal-body");
          }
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
      $("<button>", {
        type: "button",
        class: "btn btn-danger",
        text: i18next.t("c.sure"),
        click: function () {
          $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_ESP_FAC_RES + "&conf=1", function () {});
          modalConstructor("restartWait");
        },
      }).appendTo(modalBtns);
      break;

    case "deviceGallery":
      $(headerText).text(i18next.t("md.devices.gallery")); // Заголовок модального окна
      $(modalBody).empty(); // Очищаем тело модального окна
      $(modalBtns).empty(); // Очищаем кнопки модального окна

      // Создаем контейнер для галереи
      const galleryContainer = $("<div>", {
        class: "row g-3", // Bootstrap классы для сетки
      }).appendTo(modalBody);

      let selectedDevice = null; // Хранит выбранное устройство

      // Обрабатываем массив устройств
      params.t.devices.forEach((device, index) => {
        const col = $("<div>", {
          class: "col-12 col-md-4", // 3 устройства в строке
        }).appendTo(galleryContainer);

        const card = $("<div>", {
          class: "card h-100 shadow-sm device-card",
          style: "text-align: center; background-color: var(--card-bg); cursor: pointer;",
          click: function () {
            // Логика выбора устройства
            if (selectedDevice === index) {
              // Если устройство уже выбрано, снимаем выбор
              selectedDevice = null;
              $(this).removeClass("selected-device");
              $(".apply-btn").prop("disabled", true); // Деактивируем кнопку "Применить"
            } else {
              // Выбираем новое устройство
              selectedDevice = index;
              $(".device-card").removeClass("selected-device"); // Снимаем выделение с других
              $(this).addClass("selected-device");
              $(".apply-btn").prop("disabled", false); // Активируем кнопку "Применить"
            }
          },
        }).appendTo(col);

        // Добавляем изображение устройства
        $("<img>", {
          class: "card-img-top",
          src: device.image,
          alt: device.name,
          style: "object-fit: cover; height: 10em;",
        }).appendTo(card);

        const cardBody = $("<div>", {
          class: "card-body",
        }).appendTo(card);

        // Название устройства
        $("<h5>", {
          class: "card-title",
          text: device.name,
        }).appendTo(cardBody);

        // Производитель
        $("<p>", {
          class: "card-text",
          text: i18next.t("md.dev.by") + device.manufacturer,
        }).appendTo(cardBody);
      });

      // Добавляем кнопку "Закрыть"
      $("<button>", {
        type: "button",
        class: "btn btn-primary",
        text: i18next.t("c.cl"),
        click: function () {
          closeModal();
        },
      }).appendTo(modalBtns);

      // Добавляем кнопку "Применить"
      $("<button>", {
        type: "button",
        class: "btn btn-warning apply-btn",
        text: i18next.t("c.apply"),
        disabled: true, // Кнопка неактивна по умолчанию
        click: function () {
          if (selectedDevice !== null) {
            const device = params.t.devices[selectedDevice];
            applyDeviceCfg(device); // Применяем пины выбранного устройства
            closeModal();
          }
        },
      }).appendTo(modalBtns);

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
                                  <div class="alert alert-warning visually-hidden" role="alert" id="apAlert" data-i18n="p.zi.cfg.alarm"></div>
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
        const headerAndButtonContainer = $("<div>", {
          class: "d-flex justify-content-between align-items-start",
        }).appendTo(releaseBlock);
        $("<h5>", {
          class: "mb-0",
          text: release.tag_name,
        }).appendTo(headerAndButtonContainer);

        const buttonContainer = $("<div>", {
          class: "d-flex align-items-start",
        }).appendTo(headerAndButtonContainer);

        if (release.assets.length > 0) {
          const otaAsset = release.assets.find((asset) => asset.browser_download_url.endsWith(".ota.bin"));
          if (otaAsset) {
            const downloadLink = otaAsset.browser_download_url;
            $("<a>", {
              class: "btn btn-outline-warning",
              click: function () {
                var params = {};
                params["link"] = downloadLink;
                params["ver"] = release.tag_name;
                modalConstructor("flashESP", params);
              },
              "data-bs-toggle": "tooltip",
              title: i18next.t("c.inst") + " " + release.tag_name,
              text: i18next.t("c.inst"),
              role: "button",
            })
              .css("white-space", "nowrap")
              .appendTo(buttonContainer);
          }
        }
        const releaseDescriptionHtml = marked.parse(release.body);
        $("<div>", {
          class: "mt-2 release-description",
          html: releaseDescriptionHtml,
        }).appendTo(releaseBlock);
        $("<hr>").appendTo(releaseBlock);
        releaseBlock.appendTo(".modal-body");
      });
      /*$('<button>', {
				type: "button",
				"class": "btn btn-primary",
				text: i18next.t('c.cl'),
				click: function () {
					closeModal();
				}
			}).appendTo(modalBtns);*/
      modalAddClose();
      $("<button>", {
        type: "button",
        class: "btn btn-warning",
        text: i18next.t("p.to.ilfg"),
        click: function () {
          //closeModal();
          //localStorage.setItem('update_notify', 0);
          //espFlashGitWait();
          modalConstructor("flashESP");
        },
      }).appendTo(modalBtns);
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
      var waitTmr = setInterval(function () {
        $.ajax({
          url: "/",
          method: "GET",
          cache: false,
          timeout: 2000,
          success: function () {
            clearInterval(waitTmr);
            clearTimeout(timeoutTmr);
            closeModal();
            window.location = "/";
          },
          error: function (jqXHR, textStatus) {
            if (textStatus === "timeout") {
              console.log("Request timed out.");
            } else {
              console.log("Error:", textStatus);
            }
          },
        });
      }, 3000);
      var timeoutTmr = setTimeout(function () {
        clearInterval(waitTmr);
        $(modalBtns).html("");
        $(modalBody).text(i18next.t("md.esp.rst.nrps")).css("color", "red");
        $("<button>", {
          type: "button",
          class: "btn btn-warning",
          text: i18next.t("c.cl"),
          click: function () {
            closeModal();
          },
        }).appendTo(modalBtns);
      }, 60000);
      break;
    case "saveOk": // pages applied live (no reboot): plain confirmation
      $(headerText).text(i18next.t("md.ss.tt"));
      $(modalBody).text(i18next.t("md.ss.msg"));
      $("<button>", {
        type: "button",
        class: "btn btn-primary",
        text: i18next.t("c.ok"),
        click: function () {
          closeModal();
        },
      }).appendTo(modalBtns);
      break;
    /*case "keepWeb":
			$(headerText).text(i18next.t('p.ge.kw'));
			$(modalBody).text(i18next.t('md.kw.msg'));
			$('<button>', {
				type: "button",
				"class": "btn btn-primary",
				text: i18next.t('c.ok'),
				click: function () {
					closeModal();
				}
			}).appendTo(modalBtns);
			break;*/

    default:
      break;
  }
  $("#modal").modal("show");
}

function showWifiCreds() {
  $("#collapseWifiPass").collapse("show");
}

function applyDeviceCfg(d) {
  // Устанавливаем пины Ethernet
  $("#ethPhy").val(d.cfg.eth?.type ?? -1);
  $("#ethAddr").val(d.cfg.eth?.addr ?? -1);
  $("#ethMdc").val(d.cfg.eth?.mdcPin ?? -1);
  $("#ethMdio").val(d.cfg.eth?.mdioPin ?? -1);
  $("#ethPwr").val(d.cfg.eth?.pwrPin ?? -1);
  $("#ethClk").val(d.cfg.eth?.clkMode ?? -1);

  // Устанавливаем пины Misc
  $("#mistBtn").val(d.cfg.misc?.btnPin ?? -1);
  $("#mistLedPwr").val(d.cfg.misc?.ledPwrPin ?? -1);
  $("#mistLedMode").val(d.cfg.misc?.ledModePin ?? -1);
  $("#mistLedWs").val(d.cfg.misc?.ledWsPin ?? -1);

  // Устанавливаем пины UART1
  $("#1uartTx").val(d.cfg.uart1?.txPin ?? -1);
  $("#1uartRx").val(d.cfg.uart1?.rxPin ?? -1);
  $("#1uartRst").val(d.cfg.uart1?.rstPin ?? -1);
  $("#1uartBsl").val(d.cfg.uart1?.bslPin ?? -1);

  // Устанавливаем пины UART2
  $("#2uartTx").val(d.cfg.uart2?.txPin ?? -1);
  $("#2uartRx").val(d.cfg.uart2?.rxPin ?? -1);
  $("#2uartBst").val(d.cfg.uart2?.rstPin ?? -1);
  $("#2uartBsl").val(d.cfg.uart2?.bslPin ?? -1);

  // Setup board name
  $("#boardName").val(d.name ?? "Unknown");

  updateOptions();

  console.log("Device cfg applied:", d);
}

function getWifiList() {
  $("#collapseWifiPass").collapse("hide");
  $("#wifiScanPreloader").removeClass(classHide);
  $("#wifiScanButton").addClass(classHide);
  WifiEnbl(true);
  $.get(apiLink + api.actions.API_STARTWIFISCAN, function (data) {
    //visually-hidden wifiLoadSpinner
    const tmrUpdWifi = setInterval(function () {
      $.get(apiLink + api.actions.API_WIFISCANSTATUS, function (data) {
        if (!data.scanDone) return;
        if (!data.wifi) {
          alert(i18next.t("p.ne.wifi.nnf"));
        } else {
          if (data.wifi.length > 0) {
            data.wifi.forEach((elem) => {
              let $row = $("<tr class='ssidSelector' id='" + elem.ssid + "' >").appendTo("#wifiTable");
              $("<td>" + elem.ssid + "</td>").appendTo($row);
              let encryptType = "";
              switch (elem.secure) {
                case 0:
                  encryptType = "OPEN";
                  break;
                case 1:
                  encryptType = "WEP";
                  break;
                case 2:
                  encryptType = "WPA PSK";
                  break;
                case 3:
                  encryptType = "WPA2 PSK";
                  break;
                case 4:
                  encryptType = "WPA WPA2 PSK";
                  break;

                case 6:
                  encryptType = "WPA3 PSK";
                  break;
                case 7:
                  encryptType = "WPA2 WPA3 PSK";
                  break;

                default:
                  encryptType = "?";
                  break;
              }
              $("<td>" + encryptType + "</td>").appendTo($row);

              $("<td>" + elem.channel + "</td>").appendTo($row);
              $("<td>" + elem.rssi + "</td>").appendTo($row);
            });
            $("#wifiScanPreloader").addClass(classHide);
            clearInterval(tmrUpdWifi);
            $(".ssidSelector").click(function (elem) {
              $("#wifiSsid").val(elem.currentTarget.id);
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

/*function KeepWebDsbl(state) {
	$("#keepWeb").prop(disbl, state);
}*/

function EthEnbl(state) {
  state = !state;
  var dhcpEnabled = $("#ethDhcp").is(":checked");
  if (dhcpEnabled) {
    $("#ethDhcp").prop(disbl, state);
    $("#ethIp").prop(disbl, true);
    $("#ethMask").prop(disbl, true);
    $("#ethGate").prop(disbl, true);
    $("#ethDns1").prop(disbl, true);
    $("#ethDns2").prop(disbl, true);
  } else {
    $("#ethDhcp").prop(disbl, state);
    $("#ethIp").prop(disbl, state);
    $("#ethMask").prop(disbl, state);
    $("#ethGate").prop(disbl, state);
    $("#ethDns1").prop(disbl, state);
    $("#ethDns2").prop(disbl, state);
  }
}

function WifiEnbl(state) {
  $("#wifiEnbl").prop(chck, state);
  state = !state;
  var dhcpEnabled = $("#wifiDhcp").is(":checked");
  $("#wifiSsid").prop(disbl, state);
  $("#wifiPass").prop(disbl, state);
  if (dhcpEnabled) {
    $("#wifiDhcp").prop(disbl, state);
    $("#wifiIp").prop(disbl, true);
    $("#wifiMask").prop(disbl, true);
    $("#wifiGate").prop(disbl, true);
    $("#wifiDns1").prop(disbl, true);
    $("#wifiDns2").prop(disbl, true);
  } else {
    $("#wifiDhcp").prop(disbl, state);
    $("#wifiIp").prop(disbl, state);
    $("#wifiMask").prop(disbl, state);
    $("#wifiGate").prop(disbl, state);
    $("#wifiDns1").prop(disbl, state);
    $("#wifiDns2").prop(disbl, state);
  }
}

function WifiDhcpDsbl(state) {
  $("#wifiIp").prop(disbl, state);
  $("#wifiMask").prop(disbl, state);
  $("#wifiGate").prop(disbl, state);
  $("#wifiDns1").prop(disbl, state);
  $("#wifiDns2").prop(disbl, state);
}

function EthDhcpDsbl(state) {
  $("#ethIp").prop(disbl, state);
  $("#ethMask").prop(disbl, state);
  $("#ethGate").prop(disbl, state);
  $("#ethDns1").prop(disbl, state);
  $("#ethDns2").prop(disbl, state);
}

// Generic enable-groups: any control with data-dep="#checkbox" is disabled while that checkbox is off
// (or itself disabled), so chains (broker -> Home Assistant -> prefix) work. Disabled fields are not submitted.
function applyDeps() {
  for (let pass = 0; pass < 3; pass++) {
    $("[data-dep]").each(function () {
      const c = $($(this).data("dep"));
      $(this).prop(disbl, !c.prop(chck) || c.prop(disbl));
    });
  }
}
$(document).on("change", "input[type=checkbox]", applyDeps);



// ---------- Tools page: crash dump + firmware slots (GET /partinfo) ----------
let partInfo = null, partI18nHooked = false;
function partsRender() {
  if (!partInfo || !$("#appSlots").length) return;
  renderCrashDump(partInfo);
  renderAppSlots(partInfo);
  $(".masonry").masonry();
}
function partsPageInit() {
  if (!partI18nHooked && typeof i18next !== "undefined" && typeof i18next.on === "function") {
    partI18nHooked = true; // i18next may still be loading when /partinfo answers: re-render once ready / on language change
    ["loaded", "initialized", "languageChanged"].forEach((e) => i18next.on(e, partsRender));
  }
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
    .fail((x) => alert(i18next.t("p.to.cdf") + ": " + (x.responseText || x.status)));
}

function renderAppSlots(d) {
  const $b = $("#appSlots").empty();
  (d.app || []).forEach((a) => {
    const $r = $("<div>", { class: "mb-3 pb-2 border-bottom" }).appendTo($b);
    const $h = $("<div>", { class: "d-flex flex-wrap align-items-center gap-2 mb-1" }).appendTo($r);
    $("<strong>").text(a.label + (a.size ? " (" + Math.round(a.size / 1024) + " KB)" : "")).appendTo($h);
    const badge = (cls, txt) => $("<span>", { class: "badge " + cls }).text(txt).appendTo($h);
    if (a.running) badge("bg-success", i18next.t("p.to.apr"));
    if (a.boot) badge("bg-primary", i18next.t("p.to.apb"));
    if (a.empty) badge("bg-secondary", i18next.t("p.to.ape"));
    else {
      const warn = a.state === "pending" || a.state === "new";
      const bad = a.state === "invalid" || a.state === "aborted";
      badge(bad ? "bg-danger" : warn ? "bg-warning text-dark" : "bg-light text-dark border", i18next.t("p.to.ap_" + a.state));
    }
    if (!a.empty) {
      $("<div>", { class: "small text-muted" })
        .text(i18next.t("p.to.apv") + ": " + a.version + " | " + i18next.t("p.to.apd") + ": " + a.date + " " + a.time)
        .appendTo($r);
    }
    $("<button>", { type: "button", class: "btn btn-sm btn-outline-warning mt-2" })
      .text(i18next.t("p.to.apg"))
      .prop(disbl, a.empty || a.boot || a.state === "invalid" || a.state === "aborted")
      .on("click", () => bootSlot(a.label))
      .appendTo($r);
  });
}

function bootSlot(label) {
  if (!confirm(i18next.t("p.to.apq", { l: label }))) return;
  $.post("/app/boot?label=" + label)
    .done(() => modalConstructor("restartWait"))
    .fail((x) => alert(i18next.t("p.to.apf") + ": " + (x.responseText || x.status)));
}

// Settings restore: the whole backup file goes to /restore, the device reboots with the restored config
function restoreBackup(input) {
  const f = input.files[0];
  input.value = "";
  if (!f) return;
  f.text().then((txt) => {
    $.ajax({ type: "POST", url: "/restore", data: txt, contentType: "application/json", processData: false })
      .done(() => modalConstructor("restartWait"))
      .fail((x) => alert(i18next.t("p.to.bkf") + ": " + (x.responseText || x.status)));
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
  $("#webUser").prop(disbl, state);
  $("#webPass").prop(disbl, state);
  //$('#div_show1').toggle(this.checked);
}

function SeqInputDsblFw(state) {
  $("#fwIp").prop(disbl, state);
  $("#fwMask").prop(disbl, state);
  //$('#div_show2').toggle(this.checked);
}

// ---------- Tools page: file manager (/fs/*) ----------
const FB_ROOT = "/fs_data";
let fbPath = FB_ROOT;
const fbEnc = (p) => encodeURIComponent(p).replace(/%2F/g, "/");
const fbSize = (n) => (n < 1024 ? n + " B" : n < 1048576 ? (n / 1024).toFixed(1) + " KB" : (n / 1048576).toFixed(2) + " MB");
function fbErr(x) {
  alert(i18next.t("p.to.fbe") + ": " + (x.responseText || x.statusText || x.status));
}
function fbList(path) {
  if (path) fbPath = path;
  $.getJSON("/fs/list?path=" + fbEnc(fbPath))
    .done((d) => {
      fbPath = d.path;
      const $c = $("#fbCrumbs").empty();
      const parts = fbPath.slice(FB_ROOT.length).split("/").filter(Boolean);
      let acc = FB_ROOT;
      [""].concat(parts).forEach((seg, i) => {
        if (i) acc += "/" + seg;
        const p = acc;
        if (i) $c.append(" / ");
        $("<a>", { href: "#" }).text(i ? seg : "/").on("click", (e) => { e.preventDefault(); fbList(p); }).appendTo($c);
      });
      const pct = d.total ? Math.round((d.used * 100) / d.total) : 0;
      $("#fbSpace").css("width", pct + "%").toggleClass("bg-danger", pct > 90);
      $("#fbSpaceTxt").text(i18next.t("p.to.fbs", { u: fbSize(d.used), t: fbSize(d.total), f: fbSize(d.total - d.used) }));
      const $t = $("#filelist tbody").empty();
      if (fbPath !== FB_ROOT) {
        const up = fbPath.slice(0, fbPath.lastIndexOf("/")) || FB_ROOT;
        $("<tr><td>📁</td><td colspan=3></td></tr>").appendTo($t).find("td:eq(1)").append($("<a>", { href: "#" }).text("..").on("click", (e) => { e.preventDefault(); fbList(up); }));
      }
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
        $("<button>", { class: "btn btn-sm btn-outline-danger", title: i18next.t("p.to.fbx") }).text("✖").on("click", () => fbDel(full, it)).appendTo($b);
      });
      $(".masonry").masonry();
    })
    .fail((x) => { if (fbPath !== FB_ROOT) { fbPath = FB_ROOT; fbList(); } else fbErr(x); });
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
  if (/[\/\\]/.test(n)) return alert(i18next.t("p.to.fbe"));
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

function radioApplyRole(n, role) {
  if (role === undefined) role = radioCurRole(n);
  const $c = $("#radioCard" + n);
  const unsaved = role !== radioSavedRole[n];
  $("#ri" + n + "box").prop("hidden", role === 0);
  $c.find(".ri-probe, .ri-seq").prop("hidden", role === 0);
  $c.find(".ri-zs").prop("hidden", role !== 1);
  $c.find(".ri-probe button, .ri-seq button").prop(disbl, unsaved);
  $c.find(".ri-probe, .ri-seq").attr("title", unsaved ? i18next.t("p.uart.rc.nsv") : null);
  radioResult(n, null); // a role change clears the last button result
  if (role !== 0) {
    if (unsaved) radioPlaceholder(n);
    else if (radioLast[n] && radioLast[n].roleId === role) radioRender(n, radioLast[n]);
    else radioLoad(n);
  }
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
  $.get(apiLink + api.actions.API_GET_PARAM + "&param=pinState&uart=" + n).done((r) => pinRender(n, typeof r === "string" ? JSON.parse(r) : r));
}

function pinSet(n, l, el) {
  const level = el.checked ? 1 : 0;
  $.get(apiLink + api.actions.API_CMD + "&cmd=" + api.commands.CMD_UART_PIN + "&uart=" + n + "&pin=" + l + "&level=" + level)
    .done((r) => pinRender(n, typeof r === "string" ? JSON.parse(r) : r))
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
  if (d.role === "raw") return;
  if (radioUnsaved(n)) return radioPlaceholder(n);
  const dash = (v) => (v === undefined || v === null || v === "" ? "—" : v);
  let model = d.model && d.model !== "unknown" ? d.model : i18next.t("p.uart.rc.unk");
  if (d.role === "ezsp" && d.board) model = d.board;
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

const radioWaitRes = {}; // a pressed button waits for a background job (Identify): report when it is done
function radioLoad(n, extra) {
  return $.get(apiLink + api.actions.API_GET_PARAM + "&param=radioInfo&uart=" + n + (extra || "")).done((r) => {
    const d = typeof r === "string" ? JSON.parse(r) : r;
    radioRender(n, d);
    if (d.busy) radioPoll(n);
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
    .done((r) => radioResultOf(n, typeof r === "string" ? JSON.parse(r) : r))
    .fail(() => radioResult(n, "text-danger", i18next.t("c.err")))
    .always(() => $btn.prop(disbl, false));
}

function radioIdentify(n, btn) {
  if (!confirm(i18next.t("p.uart.rc.idc"))) return;
  const $btn = $(btn).prop(disbl, true);
  $.get(apiLink + api.actions.API_GET_PARAM + "&param=radioInfo&uart=" + n + "&identify=1")
    .done((r) => {
      const d = typeof r === "string" ? JSON.parse(r) : r;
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
  fetch(apiLink + api.actions.API_GET_PARAM + "&param=logStat")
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
      const set = (id, value) => {
        const el = document.getElementById(id);
        if (el) el.textContent = value === undefined || value === null ? "-" : value;
      };
      set("lgUdpSent", udp.sent);
      set("lgUdpDrop", udp.drop);
      const err = udp && udp.err ? " (" + udp.err + ")" : "";
      const errEl = document.getElementById("lgUdpErr");
      if (errEl) errEl.textContent = err;
      set("lgTcpConn", tcp.conn === true || tcp.conn === 1 ? i18next.t("c.conn") : i18next.t("c.disconn"));
      set("lgHttp", http && (http.conn === true || http.conn === 1 || http.ok) ? i18next.t("c.ok") : i18next.t("c.disconn"));
      set("lgMqtt", mqtt && (mqtt.conn === true || mqtt.conn === 1 || mqtt.ok) ? i18next.t("c.ok") : i18next.t("c.disconn"));
      set("lgSse", sse && sse.clients !== undefined ? sse.clients : "-");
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
/*
async function fetchData(url, isJson = true) {
	if (isJson) {
		return await $.getJSON(url);
	} else {
		return await $.get(url);
	}
}

async function processResponses() {
	try {
		let jsonUrl = 'https://api.github.com/repos/xyzroe/XZG/releases/latest';
		let textUrl = '/api?action=1&param=espVer';

		let [jsonData, textData] = await Promise.all([
			fetchData(jsonUrl, true),
			fetchData(textUrl, false)
		]);

		return { jsonData, textData };
	} catch (error) {
		console.error('Error while getting versions:', error);
	}
}

function compareDates(dateStr1, dateStr2) {

	dateStr1 = String(dateStr1);
	dateStr2 = String(dateStr2);
	// Преобразуем строки в объекты Date
	const date1 = new Date(dateStr1.substr(0, 4), // Год
		parseInt(dateStr1.substr(4, 2)) - 1, // Месяц (начиная с 0)
		dateStr1.substr(6, 2)); // День
	const date2 = new Date(dateStr2.substr(0, 4),
		parseInt(dateStr2.substr(4, 2)) - 1,
		dateStr2.substr(6, 2));

	// Выполняем сравнение дат
	if (date1 < date2) {
		return -1; // date1 меньше date2
	} else if (date1 > date2) {
		return 1; // date1 больше date2
	} else {
		return 0; // даты равны
	}
}
*/
/*
function checkLatestESPrelease() {


	processResponses().then(combinedData => {

		var gitVer = Number(combinedData.jsonData.tag_name);
		var localVer = Number(combinedData.textData);

		//console.log(gitVer);
		//console.log(localVer);

		var asset = combinedData.jsonData.assets[0];
		var downloadCount = 0;
		for (var i = 0; i < combinedData.jsonData.assets.length; i++) {
			downloadCount += combinedData.jsonData.assets[i].download_count;
		}
		//var localVer = Number(0);

		var releaseInfo = i18next.t('ts.esp.upd.msg', { ver: combinedData.jsonData.tag_name, count: downloadCount.toLocaleString() });

		if (compareDates(gitVer, localVer) == 1) {

			setTimeout(function () {

				if (!(localStorage.getItem('update_notify') == 1)) {
					//modalConstructor("espGitUpdate", releaseInfo);
					toastConstructor("espUpdAvail", releaseInfo);

				}
				console.log(releaseInfo)
			}, 500);
		}
		else if (compareDates(gitVer, localVer) == -1) {
			if (!(localStorage.getItem('beta_feedback') == 1)) {
				//modalConstructor("espBetaFeedback");
				toastConstructor("espBetaFb");
			}
			console.log("betaInfo")
		}
	});

}
*/

// CSS class name for dark theme
const darkTheme = "dark-theme";

// Add dark theme change here
const darkThemeSetUp = () => {
  if (getCurrentTheme() === "dark") {
    document.getElementById("toggleBtn").checked = true;
  } else {
    document.getElementById("toggleBtn").checked = false;
  }
};

const getCurrentTheme = () => (document.body.classList.contains(darkTheme) ? "dark" : "light");

//   Get user's theme preference from local storage
const selectedTheme = localStorage.getItem("selected-theme");
if (selectedTheme === "dark") {
  document.body.classList[selectedTheme === "dark" ? "add" : "remove"](darkTheme);
  darkThemeSetUp();
}

const themeButton = document.getElementById("toggleBtn");
themeButton.addEventListener("change", () => {
  document.body.classList.toggle(darkTheme);
  localStorage.setItem("selected-theme", getCurrentTheme());
  darkThemeSetUp();
});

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

$(document).ready(() => {
  const $dropdown = $("#langSel");
  $dropdown.empty();

  languages.forEach(({ text, value }) => $dropdown.append(new Option(text, value)));

  const savedLang = localStorage.getItem("selected-lang");
  const browserLang = navigator.language ? navigator.language.substring(0, 2) : navigator.userLanguage;
  let preferredLang = savedLang || (languages.some((lang) => lang.value === browserLang) ? browserLang : "en"); // 'en' как fallback

  $dropdown.val(preferredLang);
  //changeLanguage(preferredLang);
  //console.log("Selected language set to:", preferredLang);

  $dropdown.on("change", function () {
    let selectedLang = $(this).val();
    localStorage.setItem("selected-lang", selectedLang);
    changeLanguage(selectedLang);
    //console.log("Language changed to:", selectedLang);
  });
});

function localize() {
  //console.log("localize");
  const elements = document.querySelectorAll("[data-i18n]");
  elements.forEach((element) => {
    const keys = element.getAttribute("data-i18n").split(";");
    keys.forEach((key) => {
      if (key.trim()) {
        if (key.includes("[")) {
          const parts = key.split("[");
          const attr = parts[1].slice(0, -1);
          element.setAttribute(attr, i18next.t(parts[0]));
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

i18next.use(i18nextHttpBackend).init(
  {
    lng: "en",
    fallbackLng: "en",
    backend: {
      loadPath: "/json/{{lng}}.json",
    },
  },
  function (err, t) {}
);

function updateLocalizedContent() {
  //console.log("update content");
  localizeTitle(window.location.pathname);
  localize();
}

function changeLanguage(lng) {
  i18next.changeLanguage(lng, () => {
    updateLocalizedContent();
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

function sub_esp(t) {
  t = t.value.split("\\\\");
  "" != t
    ? ($("#updButton").removeAttr("disabled"), localStorage.setItem("beta_feedback", 0))
    : $("#updButton").prop(disbl, 1),
    (document.getElementById("file-input").innerHTML = "   " + t[t.length - 1]);
}

function sub_zb(t) {
  t = t.value.split("\\\\");
  "" != t ? $("#updButton_zb").removeAttr("disabled") : $("#updButton_zb").prop(disbl, 1),
    (document.getElementById("file-input_zb").innerHTML = "   " + t[t.length - 1]);
}

async function fetchReleaseData() {
  var t = await fetch("https://api.github.com/repos/xyzroe/XZG/releases");
  if (t.ok) return await t.json();
  throw new Error("GitHub API request failed: " + t.statusText);
}

async function fetchDevicesList() {
  var t = await fetch("https://mindy.cc/dev_list.json");
  if (t.ok) return await t.json();
  throw new Error("Devices list request failed: " + t.statusText);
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
    $(".nav-active").removeClass("nav-active");
    $(this).parent().addClass("nav-active");
    if (isMobile()) sidenavAutoclose(true);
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

  $(document).on("submit", "#esp_upload_form", function (e) {
    e.preventDefault();
    var formData = new FormData(this);
    modalConstructor("flashESP", formData);
  });

  $(document).on("click", "#upd_esp_git", function () {
    console.log("Update from Git started... Just be patient!");
    //localStorage.setItem("update_notify", 0);
    modalConstructor("flashESP");
  });

  $(document).on("click", "#info_esp_git", function () {
    modalConstructor("fetchGitReleases");
  });

  $(document).on("submit", "#upload_form_zb", function (e) {
    e.preventDefault();
    var formData = new FormData(this);
    /*ZBfwStartEvents(), $.ajax({
			url: "/updateZB",
			type: "POST",
			data: formData,
			contentType: false,
			processData: false,
			xhr: function () {
				var xhr = new window.XMLHttpRequest();
				xhr.upload.addEventListener("progress", function (event) {
					if (event.lengthComputable) {
						var percentComplete = event.loaded / event.total;
						$("#prg_zb").html("upload: " + Math.round(100 * percentComplete) + "%");
						$("#bar_zb").css("width", Math.round(100 * percentComplete) + "%");
					}
				}, false);
				return xhr;
			},
			success: function (data, textStatus) {
				console.log("success!"), $("#prg_zb").html("Upload completed! <br>Start validating...");
				$("#bar_zb").css("width", "0%");
			},
			error: function (xhr, textStatus, errorThrown) {
				console.log("Error:", errorThrown);
			}
		});*/
  });

  var lastEscTime = 0;
  var doublePressInterval = 300;

  $(document).on("keydown", function (e) {
    if (e.keyCode === 27) {
      // 27 - Esc
      var currentTime = new Date().getTime();
      if (currentTime - lastEscTime < doublePressInterval) {
        console.log("Double ESC press detected.");
        closeModal();
        lastEscTime = 0;
      } else {
        lastEscTime = currentTime;
      }
    }
  });

  const clockButton = document.getElementById("clock");

  clockButton.addEventListener("click", function () {
    const currentFormat = localStorage.getItem("clock_format_12h");
    const is12HourFormat = currentFormat === "true";
    localStorage.setItem("clock_format_12h", !is12HourFormat);
    console.log("Clock format set to:", !is12HourFormat ? "12-hour" : "24-hour");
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
    ethClk: e.clk || -1,
    ethMdc: v(e.mdc),
    ethMdio: v(e.mdio),
    ethPwr: v(e.pwr),
    mistBtn: v(m.btn),
    mistBtnPlr: m.btnPlr ?? 1,
    mistLedPwr: v(m.ledPwr),
    mistLedPwrPlr: m.ledPwrPlr ?? 1,
    mistLedMode: v(m.ledMode),
    mistLedModePlr: m.ledModePlr ?? 1,
    mistUartSel: v(m.uartSel),
    mistUartSelPlr: m.uartSelPlr ?? 1,
    oneWire: v(m.oneWire),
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
  $.get(apiLink + api.actions.API_GET_PARAM + "&param=hw", function (hw) {
    // gpio selects are filled asynchronously by makeGPIOs()
    setTimeout(() => setFormValues(hw), 150);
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
  $.get(apiLink + api.actions.API_GET_PARAM + "&param=hwState", function (st) {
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

// BLE proxy live status: /api?action=1&param=ble, polled every 2 s while the page is open
function blePoll() {
  if (!document.getElementById("bleAdvRate")) return; // left the page
  fetch(apiLink + api.actions.API_GET_PARAM + "&param=ble")
    .then((r) => r.json())
    .then((d) => {
      $("#bleAdvRate").text(d.advRate + " /s");
      $("#bleAdvDropped").text(d.advDropped);
      $("#bleClients").text(d.clients);
      $("#bleConnUsed").text(d.connUsed + " / " + d.connMax);
      $("#bleHeapMin").text(d.heapMin);
      const tb = $("#bleDevices").empty();
      (d.devices || []).forEach((v) => {
        const tr = $("<tr>");
        tr.append($("<td>").text(v.mac), $("<td>").text(v.name || ""), $("<td>").text(v.rssi), $("<td>").text(v.age + " s"));
        tb.append(tr);
      });
    })
    .catch(() => {})
    .finally(() => setTimeout(blePoll, 2000));
}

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
