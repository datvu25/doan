#include <Arduino.h>
#include <painlessMesh.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <RTClib.h>
#include <Wire.h>

#define MESH_PREFIX "FireAlarmNetwork"
#define MESH_PASSWORD "123456789"
#define MESH_PORT 5555

#define RX_QUEUE_SIZE 20
#define MAX_MSG_LEN 200
#define CTRL_QUEUE_SIZE 10

#define TX 17
#define RX 16
typedef struct
{
  uint32_t fromNode;
  char msg[MAX_MSG_LEN];
} MeshPacket;

typedef struct
{
  uint32_t targetNode;
  char cmd[MAX_MSG_LEN];
} ControlCmd;

Scheduler userScheduler;
painlessMesh mesh;
RTC_DS1307 rtc;
QueueHandle_t rxQueue;
QueueHandle_t ctrlQueue;

void receivedCallback(uint32_t from, String &msg);
void newConnectionCallback(uint32_t nodeId);
void processRxQueueTask(void *parameter);
void readSerialCommandTask(void *parameter);
void processControlCmdTask(void *parameter);

void processRxQueueTask(void *parameter)
{
  MeshPacket packet;
  char timeStr[25];
  char output[256];
  while (1)
  {
    if (xQueueReceive(rxQueue, &packet, portMAX_DELAY) == pdPASS)
    {

      DateTime now = rtc.now();
      sprintf(timeStr, "%04d-%02d-%02dT%02d:%02d:%02d",
              now.year(), now.month(), now.day(),
              now.hour(), now.minute(), now.second());

      snprintf(output, sizeof(output), "[%s] Node:%u | %s",
               timeStr, packet.fromNode, packet.msg);

      Serial2.println(output);
    }
  }
}

void readSerialCommandTask(void *parameter)
{
  char inputBuffer[MAX_MSG_LEN];
  int bufferIndex = 0;

  while (1)
  {
    if (Serial2.available())
    {
      char c = Serial2.read();
      if (c == '\n' || c == '\r')
      {
        if (bufferIndex > 0)
        {
          inputBuffer[bufferIndex] = '\0';
          ControlCmd cmd;
          if (sscanf(inputBuffer, "%u:%s", &cmd.targetNode, cmd.cmd) == 2)
          {
            if (xQueueSend(ctrlQueue, &cmd, pdMS_TO_TICKS(100)) == pdPASS)
            {
              Serial.printf("Control command queued for node %u\n", cmd.targetNode);
            }
            else
            {
              Serial.println("Error: Control queue full!");
            }
          }
          else
          {
            Serial.println("Error: Invalid format!");
          }

          bufferIndex = 0;
        }
      }
      else if (bufferIndex < MAX_MSG_LEN - 1)
      {
        inputBuffer[bufferIndex++] = c;
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

void processControlCmdTask(void *parameter)
{
  ControlCmd cmd;

  while (1)
  {
    if (xQueueReceive(ctrlQueue, &cmd, portMAX_DELAY) == pdPASS)
    {
      mesh.sendSingle(cmd.targetNode, cmd.cmd);
      Serial.printf("Sent control command to node %u: %s\n", cmd.targetNode, cmd.cmd);
    }
  }
}

void receivedCallback(uint32_t from, String &msg)
{
  MeshPacket packet;
  packet.fromNode = from;

  strncpy(packet.msg, msg.c_str(), MAX_MSG_LEN - 1);
  packet.msg[MAX_MSG_LEN - 1] = '\0';

  if (xQueueSend(rxQueue, &packet, 0) != pdPASS)
  {
    Serial.println("Error: Queue Full! Packet dropped.");
  }
}

void newConnectionCallback(uint32_t nodeId)
{
  Serial.printf("New Connection, nodeId = %u\n", nodeId);
  mesh.sendSingle(nodeId, "ROOT");
}

void changedConnectionCallback()
{
  Serial.printf("Changed connections\n");
}

void nodeTimeAdjustedCallback(int32_t offset)
{
}

void setup()
{
  Serial.begin(115200);
  Serial2.begin(9600, SERIAL_8N1, RX, TX);
  Wire.begin();
  delay(100);
  if (!rtc.begin())
  {
    Serial.println("Couldn't find RTC");
  }
  if (!rtc.isrunning())
  {
    Serial.println("RTC is NOT running, setting time...");
    rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
  }

  rxQueue = xQueueCreate(RX_QUEUE_SIZE, sizeof(MeshPacket));
  if (rxQueue == NULL)
  {
    Serial.println("Failed to create RX Queue");
    while (1)
    {
    }
  }

  ctrlQueue = xQueueCreate(CTRL_QUEUE_SIZE, sizeof(ControlCmd));
  if (ctrlQueue == NULL)
  {
    Serial.println("Failed to create Control Queue");
    while (1)
    {
    }
  }

  xTaskCreate(
      processRxQueueTask,
      "RxTask",
      8192,
      NULL,
      1,
      NULL);

  xTaskCreate(
      readSerialCommandTask,
      "SerialCmdTask",
      4096,
      NULL,
      1,
      NULL);

  xTaskCreate(
      processControlCmdTask,
      "ControlTask",
      4096,
      NULL,
      1,
      NULL);

  mesh.setDebugMsgTypes(ERROR | STARTUP);
  mesh.init(MESH_PREFIX, MESH_PASSWORD, &userScheduler, MESH_PORT);
  mesh.onReceive(&receivedCallback);
  mesh.onNewConnection(&newConnectionCallback);
  mesh.onChangedConnections(&changedConnectionCallback);
  mesh.onNodeTimeAdjusted(&nodeTimeAdjustedCallback);
  mesh.setRoot(true);
  mesh.setContainsRoot(true);
  mesh.sendBroadcast("ROOT");
  Serial.println("System Started. Broadcast 'ROOT' sent.");
}

void loop()
{
  mesh.update();
}