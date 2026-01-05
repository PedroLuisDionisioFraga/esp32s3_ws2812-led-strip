
/**
 * @file main.c
 * @author Pedro Luis Dionísio Fraga (pedrodfraga@hotmail.com)
 * @brief Example of using RMT Simple Encoder to control a WS2812 LED strip with
 * detailed logging.
 * @version 0.1
 * @date 2026-01-05
 *
 * @copyright Copyright (c) 2026
 *
 */

#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <math.h>
#include <string.h>

#define RMT_LED_STRIP_RESOLUTION_HZ                                            \
  10 * 1000 * 1000 // 10MHz resolution, 1 tick = 0.1us (led strip needs a high
                   // resolution)
#define RMT_LED_STRIP_GPIO_NUM 48

#define EXAMPLE_LED_NUMBERS 24

#define EXAMPLE_FRAME_DURATION_MS 50
#define EXAMPLE_ANGLE_INC_FRAME 0.02
#define EXAMPLE_ANGLE_INC_LED 0.3

// Controle de log detalhado (defina como 1 para habilitar logs verbosos)
#define ENABLE_VERBOSE_LOG 1
// Log apenas a cada N frames para não sobrecarregar o terminal
#define LOG_EVERY_N_FRAMES 50
// Log apenas os primeiros N LEDs para não poluir demais
#define LOG_FIRST_N_LEDS 3

static const char *TAG = "example";
static const char *TAG_RMT = "RMT_Protocol";
static const char *TAG_WS2812 = "WS2812";
static const char *TAG_ENCODER = "Encoder";

static uint8_t led_strip_pixels[EXAMPLE_LED_NUMBERS * 3];

// Contador para controlar a frequência de logs
static uint32_t encoder_call_count = 0;
static uint32_t frame_count = 0;

/**
 * Símbolos RMT para o protocolo WS2812
 *
 * O WS2812 usa um protocolo de temporização específico:
 * - Bit "0": Pulso alto curto (~0.3us) + pulso baixo longo (~0.9us)
 * - Bit "1": Pulso alto longo (~0.9us) + pulso baixo curto (~0.3us)
 * - Reset: Manter baixo por pelo menos 50us entre transmissões
 *
 * Cada símbolo RMT (rmt_symbol_word_t) representa uma forma de onda com:
 * - level0/duration0: primeiro nível e duração
 * - level1/duration1: segundo nível e duração
 */
static const rmt_symbol_word_t ws2812_zero = {
    .level0 = 1,
    .duration0 = 0.3 * RMT_LED_STRIP_RESOLUTION_HZ / 1000000, // T0H=0.3us
    .level1 = 0,
    .duration1 = 0.9 * RMT_LED_STRIP_RESOLUTION_HZ / 1000000, // T0L=0.9us
};

static const rmt_symbol_word_t ws2812_one = {
    .level0 = 1,
    .duration0 = 0.9 * RMT_LED_STRIP_RESOLUTION_HZ / 1000000, // T1H=0.9us
    .level1 = 0,
    .duration1 = 0.3 * RMT_LED_STRIP_RESOLUTION_HZ / 1000000, // T1L=0.3us
};

// reset defaults to 50uS
static const rmt_symbol_word_t ws2812_reset = {
    .level0 = 0,
    .duration0 = RMT_LED_STRIP_RESOLUTION_HZ / 1000000 * 50 / 2,
    .level1 = 0,
    .duration1 = RMT_LED_STRIP_RESOLUTION_HZ / 1000000 * 50 / 2,
};

/**
 * Função auxiliar para imprimir um byte em formato binário
 * NOTA: Só pode ser chamada fora de contexto ISR!
 */
static void log_byte_binary(uint8_t byte, const char *prefix) {
  char binary_str[9];
  for (int i = 7; i >= 0; i--) {
    binary_str[7 - i] = (byte & (1 << i)) ? '1' : '0';
  }
  binary_str[8] = '\0';
  ESP_LOGI(TAG_ENCODER, "%s: 0x%02X = %s", prefix, byte, binary_str);
}

/**
 * Função para logar os dados que serão codificados pelo encoder
 * IMPORTANTE: Esta função deve ser chamada ANTES de rmt_transmit(),
 * pois o encoder_callback roda em contexto de interrupção (ISR)
 * onde NÃO é seguro chamar ESP_LOGI ou outras funções de log.
 */
#if ENABLE_VERBOSE_LOG
static void log_encoder_data_before_transmit(const uint8_t *data,
                                             size_t data_size) {
  if (frame_count % LOG_EVERY_N_FRAMES != 0) {
    return;
  }

  ESP_LOGI(TAG_ENCODER, "========================================");
  ESP_LOGI(TAG_ENCODER, "Encoder irá processar frame %lu", frame_count);
  ESP_LOGI(TAG_ENCODER, "Dados totais: %d bytes (%d LEDs x 3 cores)", data_size,
           data_size / 3);
  ESP_LOGI(
      TAG_ENCODER,
      "Total de símbolos que serão gerados: %d (8 bits x %d bytes + 1 reset)",
      data_size * 8 + 1, data_size);

  // Mostrar como os primeiros bytes serão codificados
  ESP_LOGI(TAG_ENCODER, "--- Prévia da codificação (primeiros %d LEDs) ---",
           LOG_FIRST_N_LEDS);

  const char *color_names[] = {"Verde (G)", "Vermelho (R)", "Azul (B)"};

  for (int byte_idx = 0;
       byte_idx < LOG_FIRST_N_LEDS * 3 && byte_idx < data_size; byte_idx++) {
    int led_index = byte_idx / 3;
    int color_index = byte_idx % 3;
    uint8_t current_byte = data[byte_idx];

    ESP_LOGI(TAG_ENCODER, "Byte[%2d] -> LED[%d].%-12s = %3d", byte_idx,
             led_index, color_names[color_index], current_byte);

    // Mostrar representação binária e quais símbolos serão gerados
    char binary_str[9];
    char symbols_str[17]; // 8 símbolos + espaços
    for (int i = 7; i >= 0; i--) {
      binary_str[7 - i] = (current_byte & (1 << i)) ? '1' : '0';
      symbols_str[(7 - i) * 2] = (current_byte & (1 << i)) ? 'H' : 'L';
      symbols_str[(7 - i) * 2 + 1] = ' ';
    }
    binary_str[8] = '\0';
    symbols_str[15] = '\0';

    ESP_LOGI(TAG_ENCODER, "         Binário: %s", binary_str);
    ESP_LOGI(TAG_ENCODER,
             "         Símbolos: %s (H=pulso longo, L=pulso curto)",
             symbols_str);
  }

  ESP_LOGI(TAG_ENCODER, "--- Fim da prévia ---");
  ESP_LOGI(TAG_ENCODER,
           "NOTA: encoder_callback será chamado em ISR (sem logs lá)");
  ESP_LOGI(TAG_ENCODER, "========================================");
}
#endif

/**
 * Callback do encoder - Esta função é chamada pelo driver RMT para converter
 * dados brutos (bytes RGB) em símbolos RMT que representam a forma de onda.
 *
 * Parâmetros:
 * @param data         - Ponteiro para os dados a serem codificados (pixels RGB)
 * @param data_size    - Tamanho total dos dados em bytes
 * @param symbols_written - Quantos símbolos já foram escritos nesta transmissão
 * @param symbols_free - Espaço disponível no buffer de símbolos
 * @param symbols      - Buffer onde os símbolos devem ser escritos
 * @param done         - Flag para indicar que a codificação terminou
 * @param arg          - Argumento do usuário (não utilizado aqui)
 *
 * @return Número de símbolos escritos nesta chamada
 */
/**
 * Callback do encoder - Esta função é chamada pelo driver RMT para converter
 * dados brutos (bytes RGB) em símbolos RMT que representam a forma de onda.
 *
 * ⚠️  ATENÇÃO: Esta função roda em CONTEXTO DE INTERRUPÇÃO (ISR)!
 *     NÃO use ESP_LOGI, printf, malloc, ou qualquer função bloqueante aqui.
 *     Logs devem ser feitos ANTES de chamar rmt_transmit().
 *
 * Parâmetros:
 * @param data         - Ponteiro para os dados a serem codificados (pixels RGB)
 * @param data_size    - Tamanho total dos dados em bytes
 * @param symbols_written - Quantos símbolos já foram escritos nesta transmissão
 * @param symbols_free - Espaço disponível no buffer de símbolos
 * @param symbols      - Buffer onde os símbolos devem ser escritos
 * @param done         - Flag para indicar que a codificação terminou
 * @param arg          - Argumento do usuário (não utilizado aqui)
 *
 * @return Número de símbolos escritos nesta chamada
 *
 * Como funciona a codificação:
 * - Cada byte de dados (8 bits) é convertido em 8 símbolos RMT
 * - Bit '1' -> símbolo ws2812_one (pulso alto longo + baixo curto)
 * - Bit '0' -> símbolo ws2812_zero (pulso alto curto + baixo longo)
 * - Após todos os bytes, envia símbolo de reset (50us baixo)
 */
static size_t encoder_callback(const void *data, size_t data_size,
                               size_t symbols_written, size_t symbols_free,
                               rmt_symbol_word_t *symbols, bool *done,
                               void *arg) {
  // ⚠️ ESTAMOS EM ISR - NÃO USAR ESP_LOGI AQUI!
  encoder_call_count++;

  // Precisamos de no mínimo 8 espaços de símbolo para codificar um byte.
  // Só precisamos de 1 para o reset, mas é mais simples exigir 8 sempre.
  if (symbols_free < 8) {
    return 0; // Buffer cheio, aguardar mais espaço
  }

  // Calculamos a posição nos dados a partir dos símbolos já escritos.
  // Como cada byte gera 8 símbolos: data_pos = symbols_written / 8
  size_t data_pos = symbols_written / 8;
  uint8_t *data_bytes = (uint8_t *)data;

  if (data_pos < data_size) {
    // Codificar um byte em 8 símbolos RMT
    size_t symbol_pos = 0;
    uint8_t current_byte = data_bytes[data_pos];

    // Percorre cada bit do byte, do MSB ao LSB
    for (int bitmask = 0x80; bitmask != 0; bitmask >>= 1) {
      if (current_byte & bitmask) {
        symbols[symbol_pos++] = ws2812_one; // Bit 1: pulso longo
      } else {
        symbols[symbol_pos++] = ws2812_zero; // Bit 0: pulso curto
      }
    }

    return symbol_pos; // Retorna 8 (símbolos escritos)
  } else {
    // Todos os bytes já foram codificados.
    // Agora enviamos o símbolo de RESET para finalizar a transmissão.
    symbols[0] = ws2812_reset;
    *done = 1;              // Indica fim da transação
    encoder_call_count = 0; // Reset contador para próximo frame
    return 1;               // Escrevemos apenas 1 símbolo (reset)
  }
}

void app_main(void) {
  ESP_LOGI(TAG, "==============================================");
  ESP_LOGI(TAG, "    Exemplo LED Strip com Simple Encoder");
  ESP_LOGI(TAG, "==============================================");

  // Log das configurações do protocolo WS2812
  ESP_LOGI(TAG_WS2812, "--- Configuração do Protocolo WS2812 ---");
  ESP_LOGI(TAG_WS2812, "Resolução RMT: %d Hz (1 tick = %.2f us)",
           RMT_LED_STRIP_RESOLUTION_HZ,
           1000000.0 / RMT_LED_STRIP_RESOLUTION_HZ);
  ESP_LOGI(TAG_WS2812, "GPIO: %d", RMT_LED_STRIP_GPIO_NUM);
  ESP_LOGI(TAG_WS2812, "Número de LEDs: %d", EXAMPLE_LED_NUMBERS);
  ESP_LOGI(TAG_WS2812, "Bytes por LED: 3 (G, R, B) - ordem GRB!");
  ESP_LOGI(TAG_WS2812, "Total de bytes: %d", EXAMPLE_LED_NUMBERS * 3);

  // Log dos tempos de sinal
  ESP_LOGI(TAG_WS2812, "--- Temporização dos Símbolos ---");
  ESP_LOGI(TAG_WS2812, "Bit '0': HIGH=%.1fus (ticks=%d), LOW=%.1fus (ticks=%d)",
           0.3, ws2812_zero.duration0, 0.9, ws2812_zero.duration1);
  ESP_LOGI(TAG_WS2812, "Bit '1': HIGH=%.1fus (ticks=%d), LOW=%.1fus (ticks=%d)",
           0.9, ws2812_one.duration0, 0.3, ws2812_one.duration1);
  ESP_LOGI(TAG_WS2812, "RESET: LOW=50us (dividido em 2x %d ticks)",
           ws2812_reset.duration0);

  ESP_LOGI(TAG_RMT, "--- Criando Canal TX RMT ---");
  ESP_LOGI(TAG, "Create RMT TX channel");
  rmt_channel_handle_t led_chan = NULL;
  rmt_tx_channel_config_t tx_chan_config = {
      .clk_src = RMT_CLK_SRC_DEFAULT, // select source clock
      .gpio_num = RMT_LED_STRIP_GPIO_NUM,
      .mem_block_symbols =
          64, // increase the block size can make the LED less flickering
      .resolution_hz = RMT_LED_STRIP_RESOLUTION_HZ,
      .trans_queue_depth = 4, // set the number of transactions that can be
                              // pending in the background
  };

  ESP_LOGI(TAG_RMT, "Configuração do canal TX:");
  ESP_LOGI(TAG_RMT, "  - Clock source: DEFAULT (geralmente APB 80MHz)");
  ESP_LOGI(TAG_RMT, "  - GPIO: %d", tx_chan_config.gpio_num);
  ESP_LOGI(TAG_RMT, "  - Mem block symbols: %d",
           tx_chan_config.mem_block_symbols);
  ESP_LOGI(TAG_RMT, "  - Resolução: %lu Hz", tx_chan_config.resolution_hz);
  ESP_LOGI(TAG_RMT, "  - Queue depth: %d transações",
           tx_chan_config.trans_queue_depth);

  ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_chan_config, &led_chan));
  ESP_LOGI(TAG_RMT, "Canal TX criado com sucesso!");

  ESP_LOGI(TAG_ENCODER, "--- Criando Simple Encoder ---");
  ESP_LOGI(TAG, "Create simple callback-based encoder");
  rmt_encoder_handle_t simple_encoder = NULL;
  const rmt_simple_encoder_config_t simple_encoder_cfg = {
      .callback = encoder_callback
      // Note we don't set min_chunk_size here as the default of 64 is good
      // enough.
  };
  ESP_LOGI(TAG_ENCODER,
           "O encoder usa callback para converter bytes em símbolos RMT");
  ESP_LOGI(TAG_ENCODER, "Cada byte (8 bits) = 8 símbolos RMT");
  ESP_LOGI(TAG_ENCODER,
           "min_chunk_size: 64 (padrão) - símbolos processados por vez");

  ESP_ERROR_CHECK(rmt_new_simple_encoder(&simple_encoder_cfg, &simple_encoder));
  ESP_LOGI(TAG_ENCODER, "Simple encoder criado com sucesso!");

  ESP_LOGI(TAG_RMT, "--- Habilitando Canal TX ---");
  ESP_LOGI(TAG, "Enable RMT TX channel");
  ESP_ERROR_CHECK(rmt_enable(led_chan));
  ESP_LOGI(TAG_RMT, "Canal TX habilitado e pronto para transmitir!");

  ESP_LOGI(TAG, "==============================================");
  ESP_LOGI(TAG, "Start LED rainbow chase");
  ESP_LOGI(TAG, "Frame duration: %d ms", EXAMPLE_FRAME_DURATION_MS);
  ESP_LOGI(TAG, "Logs detalhados a cada %d frames", LOG_EVERY_N_FRAMES);
  ESP_LOGI(TAG, "==============================================");

  rmt_transmit_config_t tx_config = {
      .loop_count = 0, // no transfer loop
  };
  float offset = 0;
  while (1) {
#if ENABLE_VERBOSE_LOG
    if (frame_count % LOG_EVERY_N_FRAMES == 0) {
      ESP_LOGI(TAG, "");
      ESP_LOGI(TAG, ">>> Frame %lu - Calculando cores dos LEDs <<<",
               frame_count);
    }
#endif

    for (int led = 0; led < EXAMPLE_LED_NUMBERS; led++) {
      // Build RGB pixels. Each color is an offset sine, which gives a
      // hue-like effect.
      float angle = offset + (led * EXAMPLE_ANGLE_INC_LED);
      const float color_off = (M_PI * 2) / 3;

      // Nota: WS2812 usa ordem GRB, não RGB!
      uint8_t green = sin(angle + color_off * 0) * 127 + 128;
      uint8_t red = sin(angle + color_off * 1) * 127 + 128;
      uint8_t blue = sin(angle + color_off * 2) * 117 + 128;

      led_strip_pixels[led * 3 + 0] = green; // G
      led_strip_pixels[led * 3 + 1] = red;   // R
      led_strip_pixels[led * 3 + 2] = blue;  // B

#if ENABLE_VERBOSE_LOG
      // Log apenas dos primeiros LEDs para não poluir
      if (frame_count % LOG_EVERY_N_FRAMES == 0 && led < LOG_FIRST_N_LEDS) {
        ESP_LOGI(TAG_WS2812, "LED[%2d]: G=%3d R=%3d B=%3d (angle=%.2f rad)",
                 led, green, red, blue, angle);
      }
#endif
    }

#if ENABLE_VERBOSE_LOG
    if (frame_count % LOG_EVERY_N_FRAMES == 0) {
      ESP_LOGI(TAG_RMT, "Iniciando transmissão RMT de %d bytes...",
               sizeof(led_strip_pixels));
      // Log detalhado da codificação ANTES de transmitir (fora da ISR)
      log_encoder_data_before_transmit(led_strip_pixels,
                                       sizeof(led_strip_pixels));
    }
#endif

    // Flush RGB values to LEDs
    // NOTA: rmt_transmit inicia a transmissão e o encoder_callback será
    // chamado em contexto de ISR para converter bytes em símbolos RMT
    ESP_ERROR_CHECK(rmt_transmit(led_chan, simple_encoder, led_strip_pixels,
                                 sizeof(led_strip_pixels), &tx_config));

    // Aguarda a transmissão completar (bloqueante)
    ESP_ERROR_CHECK(rmt_tx_wait_all_done(led_chan, portMAX_DELAY));

#if ENABLE_VERBOSE_LOG
    if (frame_count % LOG_EVERY_N_FRAMES == 0) {
      ESP_LOGI(TAG_RMT, "Transmissão concluída! Encoder foi chamado %lu vezes.",
               (sizeof(led_strip_pixels) + 63) / 64 +
                   1); // Estimativa baseada no chunk size
      ESP_LOGI(TAG_RMT, "Total de símbolos enviados: %d",
               sizeof(led_strip_pixels) * 8 + 1);
    }
#endif

    vTaskDelay(pdMS_TO_TICKS(EXAMPLE_FRAME_DURATION_MS));

    // Increase offset to shift pattern
    offset += EXAMPLE_ANGLE_INC_FRAME;
    if (offset > 2 * M_PI) {
      offset -= 2 * M_PI;
    }

    frame_count++;
  }
}
