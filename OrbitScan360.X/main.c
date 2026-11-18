#define FCY 4000000UL // 4 MHz (zgodnie z ustawieniem FOSC/2 w MCC)
#include <libpic30.h>
#include <stdio.h>
#include "mcc_generated_files/system.h"
#include "mcc_generated_files/pin_manager.h"
#include "mcc_generated_files/tmr1.h"
#include "mcc_generated_files/mccp1_compare.h"
#include "mcc_generated_files/uart1.h"

volatile float dystans_cm = 0.0f;

// Bufor 3 ostatnich próbek dla krocz?cego filtra medianowego
float historia[3] = {-1.0f, -1.0f, -1.0f};
uint8_t indeks_historii = 0;

void uart_wyslij_tekst(const char *tekst) {
    while (*tekst) {
        UART1_Write((uint8_t)(*tekst++));
    }
}

// Szybki pojedynczy pomiar HC-SR04 z limitem zasi?gu do ~120 cm (ok. 7 ms max)
float zmierz_odleglosc_cm(void) {
    uint16_t timeout = 0;

    // Je?li poprzednie echo jeszcze nie opad?o, poczekaj krótko na stan niski
    while (ECHO_GetValue() == 1) {
        timeout++;
        if (timeout > 4000) return -1.0f;
    }

    // 1. Impuls wyzwalaj?cy 10 us na RA0 (TRIG)
    TRIG_SetLow();
    __delay_us(2);
    TRIG_SetHigh();
    __delay_us(10);
    TRIG_SetLow();

    // 2. Oczekiwanie na pocz?tek odpowiedzi na RB14 (ECHO)
    timeout = 0;
    while (ECHO_GetValue() == 0) {
        timeout++;
        if (timeout > 3000) return -1.0f;
    }

    // 3. Pomiar czasu trwania stanu wysokiego (1 tyk TMR1 = 2 us)
    TMR1_Counter16BitSet(0);
    TMR1_Start();

    while (ECHO_GetValue() == 1) {
        // 3600 tyków = 7200 us (~124 cm) - powy?ej tego od razu przerywamy czekanie
        if (TMR1_Counter16BitGet() > 3600) {
            TMR1_Stop();
            return -2.0f;
        }
    }
    TMR1_Stop();

    // 4. Przeliczenie tyków na centymetry
    uint16_t tyki = TMR1_Counter16BitGet();
    float wynik = (tyki * 2.0f) / 58.0f;

    // Odrzucenie martwej strefy poni?ej 3 cm
    if (wynik < 3.0f || wynik > 120.0f) return -1.0f;
    return wynik;
}

// Krocz?cy filtr medianowy - zero dodatkowych opó?nie? __delay_ms!
float filtruj_medianowo_w_locie(float nowa_probka) {
    historia[indeks_historii] = nowa_probka;
    indeks_historii = (indeks_historii + 1) % 3;

    float a = historia[0];
    float b = historia[1];
    float c = historia[2];
    float temp;

    if (a > b) { temp = a; a = b; b = temp; }
    if (b > c) { temp = b; b = c; c = temp; }
    if (a > b) { temp = a; a = b; b = temp; }

    return b; // Warto?? ?rodkowa z 3 ostatnich kroków pomiarowych
}

void wykonaj_pomiar_i_wyslij(uint16_t aktualna_pozycja) {
    char bufor[24];

    float surowy = zmierz_odleglosc_cm();
    dystans_cm = filtruj_medianowo_w_locie(surowy);

    if (dystans_cm > 3.0f && dystans_cm < 20.0f) {
        LED1_SetLow();
    } else {
        LED1_SetHigh();
    }

    uint16_t kat_przedni = (uint16_t)(((uint32_t)(aktualna_pozycja - 660) * 180UL) / (2500 - 660));
    uint16_t kat_tylny = kat_przedni + 180;

    int16_t dyst_x10 = (int16_t)(dystans_cm * 10.0f);
    if (dyst_x10 <= 0) {
        sprintf(bufor, "%u,-1.0\r\n", kat_tylny);
    } else {
        sprintf(bufor, "%u,%d.%d\r\n", kat_tylny, dyst_x10 / 10, dyst_x10 % 10);
    }

    uart_wyslij_tekst(bufor);
}

int main(void) {
    SYSTEM_Initialize();
    LED1_SetHigh();

    uint16_t pozycja;
    uint8_t licznik_krokow = 0;

    while (1) {
        // 1. P?ynny ruch od min (660) do max (2500)
        for (pozycja = 660; pozycja <= 2500; pozycja += 5) {
            MCCP1_COMPARE_DualCompareValueSet(1, pozycja);

            licznik_krokow++;
            if (licznik_krokow >= 6) {
                wykonaj_pomiar_i_wyslij(pozycja);
                licznik_krokow = 0;
            } else {
                __delay_ms(5); // Czekaj 5 ms tylko w krokach bez pomiaru
            }
        }

        // Krótka pauza na kra?cu (120 ms)
        for (uint8_t i = 0; i < 3; i++) {
            wykonaj_pomiar_i_wyslij(2500);
            __delay_ms(30);
        }

        // 2. P?ynny ruch z powrotem od max (2500) do min (660)
        for (pozycja = 2500; pozycja >= 660; pozycja -= 5) {
            MCCP1_COMPARE_DualCompareValueSet(1, pozycja);

            licznik_krokow++;
            if (licznik_krokow >= 6) {
                wykonaj_pomiar_i_wyslij(pozycja);
                licznik_krokow = 0;
            } else {
                __delay_ms(5);
            }
        }

        // Krótka pauza na kra?cu (120 ms)
        for (uint8_t i = 0; i < 3; i++) {
            wykonaj_pomiar_i_wyslij(660);
            __delay_ms(30);
        }
    }

    return 1;
}