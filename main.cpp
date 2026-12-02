#include <Arduino.h>

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <NimBLEDevice.h>
#include "mbedtls/sha256.h"
/*
  ============================================================
  GLUCOSE POD - ESP32-C3 SuperMini
  LibreLinkUp -> Wi-Fi -> ESP32 -> BLE -> Zwift
  ============================================================
  PAS D'ECRAN OLED
  Fonctionnement :
  LibreLinkUp
       |
       | Wi-Fi / HTTPS
       v
    ESP32-C3
       |
       | Bluetooth BLE
       v
   GLUCOSE POD
       |
       v
      ZWIFT
       |
       +--> Cadence = Glycemie
  Association Zwift :
  Vitesse  -> Tapis Decathlon
  Cadence  -> GLUCOSE POD
  Exemples :
   68 mg/dL -> 68 SPM
   95 mg/dL -> 95 SPM
  145 mg/dL -> 145 SPM
  240 mg/dL -> 240 SPM
  280 mg/dL -> 255 SPM
  Si la donnee LibreLinkUp est absente ou agee de plus
  de 180 secondes :
      Cadence Zwift = 255
  Bibliotheques necessaires :
  - ArduinoJson
  - NimBLE-Arduino
  ESP32-C3 / NimBLE-Arduino 2.x
*/
// ============================================================
// 1. WI-FI
// ============================================================

const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";

// =====================================================
// 2. CONNEXION LIBRELINKUP
// =====================================================

const char* LIBRE_EMAIL    = "YOUR_LIBRELINKUP_EMAIL";
const char* LIBRE_PASSWORD = "YOUR_LIBRELINKUP_PASSWORD";


String apiBaseUrl =
  "https://api-eu.libreview.io";
const char* API_PRODUCT =
  "llu.android";
const char* API_VERSION =
  "4.17.0";
// ============================================================
// 3. TEMPORISATIONS
// ============================================================
// Lecture LibreLinkUp toutes les 60 secondes.
constexpr unsigned long API_INTERVAL_MS =
  60000UL;
// Nouvelle tentative apres erreur.
constexpr unsigned long API_RETRY_AFTER_ERROR_MS =
  15000UL;
// Nouvelle tentative Wi-Fi.
constexpr unsigned long WIFI_RETRY_MS =
  10000UL;
// Timeout HTTPS.
constexpr uint16_t HTTP_TIMEOUT_MS =
  15000;
// ============================================================
// 4. BLUETOOTH ZWIFT
// ============================================================
// Nom visible dans Zwift.
const char* BLE_DEVICE_NAME =
  "GLUCOSE POD";
// Running Speed and Cadence Service.
#define RSC_SERVICE_UUID \
  "1814"
// RSC Measurement.
#define RSC_MEASUREMENT_UUID \
  "2A53"
// RSC Feature.
#define RSC_FEATURE_UUID \
  "2A54"
// Envoi BLE toutes les secondes.
constexpr unsigned long BLE_UPDATE_MS =
  1000UL;
// Donnee LibreLinkUp consideree obsolete
// apres trois minutes.
constexpr unsigned long BLE_MAX_GLUCOSE_AGE_SECONDS =
  180UL;
// Valeur envoyee si donnee absente / obsolete.
constexpr uint8_t BLE_INVALID_GLUCOSE_VALUE =
  255;
// ============================================================
// 5. STRUCTURE GLYCEMIE
// ============================================================
struct GlucoseData
{
  int value = -1;
  int trend = 0;
  bool valid = false;
  unsigned long lastSuccessfulRequestMillis = 0;
};
GlucoseData glucose;
// ============================================================
// 6. VARIABLES LIBRELINKUP
// ============================================================
String authToken = "";
String patientId = "";
String accountIdHash = "";
// ============================================================
// 7. VARIABLES TEMPORISATION
// ============================================================
unsigned long lastApiAttempt = 0;
unsigned long lastWifiAttempt = 0;
unsigned long currentApiInterval = 0;
bool requestInProgress = false;
// ============================================================
// 8. VARIABLES BLE
// ============================================================
NimBLECharacteristic* pRscMeasurement =
  nullptr;
bool bleDeviceConnected =
  false;
bool bleNotificationEnabled =
  false;
unsigned long lastBleUpdate =
  0;
// ============================================================
// 9. SHA256
// ============================================================
String sha256(const String& input)
{
  unsigned char hash[32];
  mbedtls_sha256_context context;
  mbedtls_sha256_init(
    &context
  );
  mbedtls_sha256_starts(
    &context,
    0
  );
  mbedtls_sha256_update(
    &context,
    reinterpret_cast<const unsigned char*>(
      input.c_str()
    ),
    input.length()
  );
  mbedtls_sha256_finish(
    &context,
    hash
  );
  mbedtls_sha256_free(
    &context
  );
  char result[65];
  for (int i = 0; i < 32; i++)
  {
    sprintf(
      result + i * 2,
      "%02x",
      hash[i]
    );
  }
  result[64] = '\0';
  return String(result);
}
// ============================================================
// 10. TENDANCE
// ============================================================
String trendText(int trend)
{
  switch (trend)
  {
    case 1:
      return "--";
    case 2:
      return "-";
    case 3:
      return "=";
    case 4:
      return "+";
    case 5:
      return "++";
    default:
      return "?";
  }
}
// ============================================================
// 11. AGE DE LA DERNIERE MESURE VALIDE
// ============================================================
unsigned long getRequestAgeSeconds()
{
  if (!glucose.valid)
  {
    return 0;
  }
  return
    (
      millis()
      - glucose.lastSuccessfulRequestMillis
    )
    / 1000UL;
}
// ============================================================
// 12. REGIONS LIBRELINKUP
// ============================================================
String normalizeRegion(String region)
{
  region.toLowerCase();
  region.trim();
  return region;
}
String baseUrlForRegion(String region)
{
  region =
    normalizeRegion(region);
  if (region == "eu")
    return "https://api-eu.libreview.io";
  if (region == "eu2")
    return "https://api-eu2.libreview.io";
  if (region == "fr")
    return "https://api-fr.libreview.io";
  if (region == "de")
    return "https://api-de.libreview.io";
  if (region == "us")
    return "https://api.libreview.io";
  if (region == "ca")
    return "https://api-ca.libreview.io";
  if (region == "au")
    return "https://api-au.libreview.io";
  if (region == "ap")
    return "https://api-ap.libreview.io";
  if (region == "ae")
    return "https://api-ae.libreview.io";
  if (region == "jp")
    return "https://api-jp.libreview.io";
  return "";
}
// ============================================================
// 13. OUTILS JSON
// ============================================================
String jsonString(
  JsonVariantConst object,
  const char* k1,
  const char* k2 = nullptr,
  const char* k3 = nullptr
)
{
  if (k1 && !object[k1].isNull())
  {
    return object[k1].as<String>();
  }
  if (k2 && !object[k2].isNull())
  {
    return object[k2].as<String>();
  }
  if (k3 && !object[k3].isNull())
  {
    return object[k3].as<String>();
  }
  return "";
}
int jsonInt(
  JsonVariantConst object,
  const char* k1,
  const char* k2 = nullptr,
  int fallback = -1
)
{
  if (k1 && !object[k1].isNull())
  {
    return object[k1].as<int>();
  }
  if (k2 && !object[k2].isNull())
  {
    return object[k2].as<int>();
  }
  return fallback;
}
// ============================================================
// 14. CALLBACK CONNEXION BLE
// ============================================================
class BleServerCallbacks :
  public NimBLEServerCallbacks
{
  void onConnect(
    NimBLEServer* pServer,
    NimBLEConnInfo& connInfo
  ) override
  {
    bleDeviceConnected =
      true;
    Serial.println();
    Serial.println(
      "=============================="
    );
    Serial.println(
      "ZWIFT CONNECTE"
    );
    Serial.println(
      "=============================="
    );
  }
  void onDisconnect(
    NimBLEServer* pServer,
    NimBLEConnInfo& connInfo,
    int reason
  ) override
  {
    bleDeviceConnected =
      false;
    bleNotificationEnabled =
      false;
    Serial.println();
    Serial.println(
      "ZWIFT DECONNECTE"
    );
    Serial.print(
      "Raison BLE : 0x"
    );
    Serial.println(
      reason,
      HEX
    );
    // GLUCOSE POD redevient visible.
    NimBLEDevice::startAdvertising();
  }
};
// ============================================================
// 15. CALLBACK ABONNEMENT RSC
// ============================================================
class RscMeasurementCallbacks :
  public NimBLECharacteristicCallbacks
{
  void onSubscribe(
    NimBLECharacteristic* pCharacteristic,
    NimBLEConnInfo& connInfo,
    uint16_t subValue
  ) override
  {
    bleNotificationEnabled =
      (subValue & 0x01);
    if (bleNotificationEnabled)
    {
      Serial.println(
        "Zwift abonne aux mesures"
      );
      // Force un premier envoi.
      lastBleUpdate = 0;
    }
    else
    {
      Serial.println(
        "Zwift desabonne"
      );
    }
  }
};
// ============================================================
// 16. INITIALISATION BLE
// ============================================================
void initGlucosePodBle()
{
  Serial.println();
  Serial.println(
    "Initialisation GLUCOSE POD"
  );
  NimBLEDevice::init(
    BLE_DEVICE_NAME
  );
  NimBLEServer* pServer =
    NimBLEDevice::createServer();
  pServer->setCallbacks(
    new BleServerCallbacks()
  );
  // ----------------------------------------------------------
  // Création service RSC.
  // ----------------------------------------------------------
  NimBLEService* pRscService =
    pServer->createService(
      RSC_SERVICE_UUID
    );
  // ----------------------------------------------------------
  // RSC Measurement.
  // ----------------------------------------------------------
  pRscMeasurement =
    pRscService->createCharacteristic(
      RSC_MEASUREMENT_UUID,
      NIMBLE_PROPERTY::NOTIFY
    );
  pRscMeasurement->setCallbacks(
    new RscMeasurementCallbacks()
  );
  // ----------------------------------------------------------
  // RSC Feature.
  // ----------------------------------------------------------
  NimBLECharacteristic* pRscFeature =
    pRscService->createCharacteristic(
      RSC_FEATURE_UUID,
      NIMBLE_PROPERTY::READ
    );
  // Pas de fonctionnalites optionnelles.
  uint8_t featureValue[2] =
  {
    0x00,
    0x00
  };
  pRscFeature->setValue(
    featureValue,
    sizeof(featureValue)
  );
  // ----------------------------------------------------------
  // Demarrage du service.
  // ----------------------------------------------------------
  pRscService->start();
  // ----------------------------------------------------------
  // Advertising.
  // ----------------------------------------------------------
  NimBLEAdvertising* pAdvertising =
    NimBLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(
    RSC_SERVICE_UUID
  );
  pAdvertising->setName(
    BLE_DEVICE_NAME
  );
  pAdvertising->start();
  Serial.println(
    "GLUCOSE POD actif"
  );
  Serial.println(
    "En attente de Zwift..."
  );
}
// ============================================================
// 17. CONVERSION GLYCEMIE -> CADENCE
// ============================================================
uint8_t getGlucoseCadenceValue()
{
  // ----------------------------------------------------------
  // Pas encore de donnée valide.
  // ----------------------------------------------------------
  if (!glucose.valid)
  {
    return
      BLE_INVALID_GLUCOSE_VALUE;
  }
  // ----------------------------------------------------------
  // Donnée trop ancienne.
  // ----------------------------------------------------------
  unsigned long age =
    getRequestAgeSeconds();
  if (
    age >
    BLE_MAX_GLUCOSE_AGE_SECONDS
  )
  {
    return
      BLE_INVALID_GLUCOSE_VALUE;
  }
  // ----------------------------------------------------------
  // Valeur invalide.
  // ----------------------------------------------------------
  if (glucose.value < 0)
  {
    return
      BLE_INVALID_GLUCOSE_VALUE;
  }
  // ----------------------------------------------------------
  // Saturation haute.
  // ----------------------------------------------------------
  if (glucose.value > 255)
  {
    return 255;
  }
  // ----------------------------------------------------------
  // Valeur directe.
  // ----------------------------------------------------------
  return
    static_cast<uint8_t>(
      glucose.value
    );
}
// ============================================================
// 18. ENVOI GLYCEMIE VERS ZWIFT
// ============================================================
void sendGlucoseToZwift()
{
  if (
    pRscMeasurement == nullptr
  )
  {
    return;
  }
  uint8_t cadence =
    getGlucoseCadenceValue();
  /*
    RSC Measurement :
    byte 0 :
      flags
    byte 1 :
      vitesse LSB
    byte 2 :
      vitesse MSB
    byte 3 :
      cadence
    La vitesse est volontairement à zéro.
    Elle est fournie à Zwift
    par le tapis Decathlon.
  */
  uint8_t packet[4];
  // Running.
  packet[0] =
    0x04;
  // Vitesse = 0.
  packet[1] =
    0x00;
  packet[2] =
    0x00;
  // Glycémie -> cadence.
  packet[3] =
    cadence;
  // ----------------------------------------------------------
  // Notification BLE.
  // ----------------------------------------------------------
  pRscMeasurement->setValue(
    packet,
    sizeof(packet)
  );
  pRscMeasurement->notify();
  // ----------------------------------------------------------
  // Debug série.
  // ----------------------------------------------------------
  Serial.print(
    "ZWIFT -> "
  );
  Serial.print(
    cadence
  );
  Serial.print(
    " SPM"
  );
  if (glucose.valid)
  {
    Serial.print(
      " | glucose = "
    );
    Serial.print(
      glucose.value
    );
    Serial.print(
      " mg/dL"
    );
    Serial.print(
      " | age = "
    );
    Serial.print(
      getRequestAgeSeconds()
    );
    Serial.print(
      " s"
    );
    if (
      getRequestAgeSeconds()
      >
      BLE_MAX_GLUCOSE_AGE_SECONDS
    )
    {
      Serial.print(
        " | ANCIEN"
      );
    }
    if (
      glucose.value > 255
    )
    {
      Serial.print(
        " | SATURATION"
      );
    }
  }
  else
  {
    Serial.print(
      " | PAS DE DONNEE"
    );
  }
  Serial.println();
}
// ============================================================
// 19. GESTION BLE
// ============================================================
void manageBle()
{
  if (!bleDeviceConnected)
  {
    return;
  }
  if (!bleNotificationEnabled)
  {
    return;
  }
  bool firstTransmission =
    (lastBleUpdate == 0);
  bool intervalElapsed =
    (
      millis()
      - lastBleUpdate
      >= BLE_UPDATE_MS
    );
  if (
    !firstTransmission
    &&
    !intervalElapsed
  )
  {
    return;
  }
  lastBleUpdate =
    millis();
  sendGlucoseToZwift();
}
// ============================================================
// 20. CONNEXION WI-FI
// ============================================================
void connectWiFi()
{
  if (
    WiFi.status()
    == WL_CONNECTED
  )
  {
    return;
  }
  Serial.println();
  Serial.print(
    "Connexion Wi-Fi : "
  );
  Serial.println(
    WIFI_SSID
  );
  WiFi.mode(
    WIFI_STA
  );
  WiFi.setAutoReconnect(
    true
  );
  WiFi.persistent(
    false
  );
  WiFi.begin(
    WIFI_SSID,
    WIFI_PASSWORD
  );
  unsigned long start =
    millis();
  while (
    WiFi.status()
      != WL_CONNECTED
    &&
    millis() - start
      < 15000UL
  )
  {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  if (
    WiFi.status()
    == WL_CONNECTED
  )
  {
    Serial.println(
      "Wi-Fi OK"
    );
    Serial.print(
      "IP : "
    );
    Serial.println(
      WiFi.localIP()
    );
  }
  else
  {
    Serial.println(
      "Wi-Fi absent"
    );
  }
}
// ============================================================
// 21. HEADERS LIBRELINKUP
// ============================================================
void configureCommonHeaders(
  HTTPClient& http
)
{
  http.addHeader(
    "Content-Type",
    "application/json"
  );
  http.addHeader(
    "Accept",
    "application/json"
  );
  http.addHeader(
    "product",
    API_PRODUCT
  );
  http.addHeader(
    "version",
    API_VERSION
  );
  http.addHeader(
    "Cache-Control",
    "no-cache"
  );
}
void configureAuthenticatedHeaders(
  HTTPClient& http
)
{
  configureCommonHeaders(
    http
  );
  http.addHeader(
    "Authorization",
    "Bearer " + authToken
  );
  if (
    accountIdHash.length() > 0
  )
  {
    http.addHeader(
      "Account-Id",
      accountIdHash
    );
  }
}
// ============================================================
// 22. AUTHENTIFICATION LIBRELINKUP
// ============================================================
bool authenticateLibreLinkUp()
{
  if (
    WiFi.status()
    != WL_CONNECTED
  )
  {
    return false;
  }
  for (
    int attempt = 0;
    attempt < 2;
    attempt++
  )
  {
    WiFiClientSecure client;
    client.setInsecure();
    client.setTimeout(
      HTTP_TIMEOUT_MS / 1000
    );
    HTTPClient http;
    http.setTimeout(
      HTTP_TIMEOUT_MS
    );
    String url =
      apiBaseUrl
      + "/llu/auth/login";
    Serial.print(
      "Login : "
    );
    Serial.println(
      url
    );
    if (
      !http.begin(
        client,
        url
      )
    )
    {
      Serial.println(
        "HTTPS impossible"
      );
      return false;
    }
    configureCommonHeaders(
      http
    );
    JsonDocument request;
    request["email"] =
      LIBRE_EMAIL;
    request["password"] =
      LIBRE_PASSWORD;
    String body;
    serializeJson(
      request,
      body
    );
    int code =
      http.POST(
        body
      );
    String response =
      http.getString();
    http.end();
    Serial.print(
      "Login HTTP : "
    );
    Serial.println(
      code
    );
    if (
      code < 200
      ||
      code >= 300
    )
    {
      return false;
    }
    JsonDocument json;
    DeserializationError error =
      deserializeJson(
        json,
        response
      );
    if (error)
    {
      Serial.print(
        "Erreur JSON login : "
      );
      Serial.println(
        error.c_str()
      );
      return false;
    }
    bool redirect =
      json["data"]["redirect"]
      | false;
    String region =
      json["data"]["region"]
      | "";
    if (
      redirect
      ||
      region.length() > 0
    )
    {
      String newUrl =
        baseUrlForRegion(
          region
        );
      Serial.print(
        "Region : "
      );
      Serial.println(
        region
      );
      if (
        newUrl.length() == 0
        ||
        newUrl == apiBaseUrl
      )
      {
        return false;
      }
      apiBaseUrl =
        newUrl;
      continue;
    }
    authToken =
      json["data"]["authTicket"]["token"]
      | "";
    if (
      authToken.length() == 0
    )
    {
      authToken =
        json["data"]["token"]
        | "";
    }
    if (
      authToken.length() == 0
    )
    {
      authToken =
        json["authTicket"]["token"]
        | "";
    }
    String accountId =
      json["data"]["user"]["id"]
      | "";
    if (
      authToken.length() == 0
    )
    {
      Serial.println(
        "Token absent"
      );
      return false;
    }
    if (
      accountId.length() > 0
    )
    {
      accountIdHash =
        sha256(
          accountId
        );
    }
    else
    {
      accountIdHash = "";
    }
    Serial.println(
      "Authentification LibreLinkUp OK"
    );
    return true;
  }
  return false;
}
// ============================================================
// 23. RECUPERATION PATIENT
// ============================================================
bool fetchPatientId()
{
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(
    HTTP_TIMEOUT_MS / 1000
  );
  HTTPClient http;
  http.setTimeout(
    HTTP_TIMEOUT_MS
  );
  String url =
    apiBaseUrl
    + "/llu/connections";
  if (
    !http.begin(
      client,
      url
    )
  )
  {
    return false;
  }
  configureAuthenticatedHeaders(
    http
  );
  int code =
    http.GET();
  String response =
    http.getString();
  http.end();
  Serial.print(
    "Connections HTTP : "
  );
  Serial.println(
    code
  );
  if (code == 401)
  {
    authToken = "";
    patientId = "";
    return false;
  }
  if (
    code < 200
    ||
    code >= 300
  )
  {
    return false;
  }
  JsonDocument json;
  if (
    deserializeJson(
      json,
      response
    )
  )
  {
    return false;
  }
  JsonVariantConst first =
    json["data"][0];
  patientId =
    jsonString(
      first,
      "patientId",
      "id"
    );
  if (
    patientId.length() == 0
  )
  {
    Serial.println(
      "Patient absent"
    );
    return false;
  }
  Serial.println(
    "Patient OK"
  );
  return true;
}
// ============================================================
// 24. RECUPERATION GLYCEMIE
// ============================================================
bool fetchLatestMeasurement()
{
  if (
    WiFi.status()
    != WL_CONNECTED
  )
  {
    return false;
  }
  // ----------------------------------------------------------
  // Authentification si nécessaire.
  // ----------------------------------------------------------
  if (
    authToken.length() == 0
    &&
    !authenticateLibreLinkUp()
  )
  {
    return false;
  }
  // ----------------------------------------------------------
  // Patient.
  // ----------------------------------------------------------
  if (
    patientId.length() == 0
    &&
    !fetchPatientId()
  )
  {
    return false;
  }
  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(
    HTTP_TIMEOUT_MS / 1000
  );
  HTTPClient http;
  http.setTimeout(
    HTTP_TIMEOUT_MS
  );
  String url =
    apiBaseUrl
    + "/llu/connections/"
    + patientId
    + "/graph";
  if (
    !http.begin(
      client,
      url
    )
  )
  {
    return false;
  }
  configureAuthenticatedHeaders(
    http
  );
  int code =
    http.GET();
  String response =
    http.getString();
  http.end();
  Serial.print(
    "Mesure HTTP : "
  );
  Serial.println(
    code
  );
  if (code == 401)
  {
    authToken = "";
    patientId = "";
    Serial.println(
      "Session expiree"
    );
    return false;
  }
  if (
    code < 200
    ||
    code >= 300
  )
  {
    Serial.println(
      "Erreur serveur"
    );
    return false;
  }
  JsonDocument json;
  DeserializationError error =
    deserializeJson(
      json,
      response
    );
  if (error)
  {
    Serial.print(
      "Erreur JSON : "
    );
    Serial.println(
      error.c_str()
    );
    return false;
  }
  JsonVariantConst measurement =
    json["data"]
        ["connection"]
        ["glucoseMeasurement"];
  if (
    measurement.isNull()
  )
  {
    measurement =
      json["data"]
          ["connection"]
          ["glucoseItem"];
  }
  if (
    measurement.isNull()
  )
  {
    Serial.println(
      "Mesure absente"
    );
    return false;
  }
  int newValue =
    jsonInt(
      measurement,
      "Value",
      "value",
      -1
    );
  int newTrend =
    jsonInt(
      measurement,
      "TrendArrow",
      "trend",
      0
    );
  if (
    newValue < 0
  )
  {
    Serial.println(
      "Valeur absente"
    );
    return false;
  }
  // ----------------------------------------------------------
  // Mise a jour après réponse valide.
  // ----------------------------------------------------------
  glucose.value =
    newValue;
  glucose.trend =
    newTrend;
  glucose.valid =
    true;
  glucose.lastSuccessfulRequestMillis =
    millis();
  // ----------------------------------------------------------
  // Debug.
  // ----------------------------------------------------------
  Serial.println();
  Serial.println(
    "=============================="
  );
  Serial.print(
    "GLYCEMIE : "
  );
  Serial.print(
    glucose.value
  );
  Serial.println(
    " mg/dL"
  );
  Serial.print(
    "TENDANCE : "
  );
  Serial.println(
    trendText(
      glucose.trend
    )
  );
  Serial.println(
    "=============================="
  );
  return true;
}
// ============================================================
// 25. GESTION WI-FI
// ============================================================
void manageWiFi()
{
  if (
    WiFi.status()
    == WL_CONNECTED
  )
  {
    return;
  }
  bool firstAttempt =
    (lastWifiAttempt == 0);
  bool retryElapsed =
    (
      millis()
      - lastWifiAttempt
      >= WIFI_RETRY_MS
    );
  if (
    firstAttempt
    ||
    retryElapsed
  )
  {
    lastWifiAttempt =
      millis();
    connectWiFi();
    if (
      WiFi.status()
      == WL_CONNECTED
    )
    {
      lastApiAttempt = 0;
      currentApiInterval = 0;
    }
  }
}
// ============================================================
// 26. GESTION API LIBRELINKUP
// ============================================================
void manageApi()
{
  if (
    WiFi.status()
      != WL_CONNECTED
    ||
    requestInProgress
  )
  {
    return;
  }
  bool firstRequest =
    (lastApiAttempt == 0);
  bool elapsed =
    (
      currentApiInterval == 0
      ||
      millis()
      - lastApiAttempt
      >= currentApiInterval
    );
  if (
    !firstRequest
    &&
    !elapsed
  )
  {
    return;
  }
  requestInProgress =
    true;
  lastApiAttempt =
    millis();
  Serial.println();
  Serial.println(
    "Interrogation LibreLinkUp..."
  );
  bool success =
    fetchLatestMeasurement();
  if (success)
  {
    currentApiInterval =
      API_INTERVAL_MS;
    Serial.println(
      "Prochaine requete dans 60 s"
    );
    // --------------------------------------------------------
    // Si Zwift est connecté, envoyer immédiatement
    // la nouvelle valeur.
    // --------------------------------------------------------
    if (
      bleDeviceConnected
      &&
      bleNotificationEnabled
    )
    {
      sendGlucoseToZwift();
      lastBleUpdate =
        millis();
    }
  }
  else
  {
    currentApiInterval =
      API_RETRY_AFTER_ERROR_MS;
    Serial.println(
      "Echec -> nouvel essai dans 15 s"
    );
  }
  requestInProgress =
    false;
}
// ============================================================
// 27. SETUP
// ============================================================
void setup()
{
  Serial.begin(
    115200
  );
  // Pas d'attente du moniteur série.
  delay(500);
  Serial.println();
  Serial.println(
    "================================"
  );
  Serial.println(
    "       GLUCOSE POD"
  );
  Serial.println(
    " ESP32-C3 / LIBRELINKUP / ZWIFT"
  );
  Serial.println(
    "================================"
  );
  // ----------------------------------------------------------
  // Bluetooth.
  // ----------------------------------------------------------
  initGlucosePodBle();
  // ----------------------------------------------------------
  // Wi-Fi.
  // ----------------------------------------------------------
  connectWiFi();
  // ----------------------------------------------------------
  // Force la première interrogation LibreLinkUp.
  // ----------------------------------------------------------
  lastApiAttempt = 0;
  currentApiInterval = 0;
}
// ============================================================
// 28. LOOP
// ============================================================
void loop()
{
  // Gestion reconnexion Wi-Fi.
  manageWiFi();
  // Gestion LibreLinkUp.
  manageApi();
  // Gestion Bluetooth / Zwift.
  manageBle();
  delay(20);
}
