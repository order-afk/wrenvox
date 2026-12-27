#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <string>

#include "normalizer_testing.h"

using namespace wrenvox;

TEST_CASE("a currency sign in front is spoken after the scale word") {
  CheckRows({
      {"₺5 milyon", "beş milyon lira"},
      {"$1,5 milyar", "bir virgül beş milyar dolar"},
      {"$2,5 milyar", "iki virgül beş milyar dolar"},
      {"₺5 milyon'a", "beş milyon liraya"},
      {"₺5 milyon’a", "beş milyon liraya"},
      {"₺5 milyonluk ev", "beş milyon liralık ev"},
      {"₺5 MİLYON'DAN", "beş milyon liradan"},
      {"₺300 bin", "üç yüz bin lira"},
      {"₺300 bine", "üç yüz bin liraya"},
      {"₺2 trilyon.", "iki trilyon lira."},
      {"$5,25 milyar", "beş virgül yirmi beş milyar dolar"},
      {"₺1.500 milyon", "bin beş yüz milyon lira"},
      {"₺5milyon", "beş milyon lira"},
      {"-₺5 milyon", "eksi beş milyon lira"},
      {"₺50 bin/kg", "kilogramda elli bin lira"},
      {"₺5 milyon 300 bin'e", "beş milyon üç yüz bin liraya"},
      {"₺5 milyon 300 kişi", "beş milyon lira üç yüz kişi"},
  });
}

TEST_CASE("a word that only begins like a scale word is no scale word") {
  CheckRows({
      {"₺5 milyoner", "beş lira milyoner"},
      {"₺5 bina", "beş lira bina"},  // "bin" takes -e, not -a
      {"₺5 bingöl", "beş lira bingöl"},
      {"₺5'e milyon", "beş liraya milyon"},
      {"₺5, milyon", "beş lira, milyon"},
  });
}

TEST_CASE("the words of a scaled amount know their place") {
  CHECK(Show("₺5 milyon") == "beş 1-2 | milyon 3-9 | lira 0-1");
  CHECK(Show("₺5 milyon'a") == "beş 1-2 | milyon 3-11 | liraya 0-1");
}
