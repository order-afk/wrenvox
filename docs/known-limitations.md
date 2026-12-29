# Known limitations of v1

## Stress

The rules are in `frontend/src/stress.h`, their data in `frontend/data/stress_suffixes.tsv`, `place_names.tsv` and `lexicon.tsv`. Where no rule applies, the last syllable is stressed. That is wrong in these cases:

| Case | Example | v1 says | Spoken |
|---|---|---|---|
| Consonant + `-la/-le`, unless `lexicon.tsv` has the noun. It cannot be told apart from "tarla" or "başla" | okulla | `okuɫɫˈa` | `okˈuɫɫa` |
| Copula behind a consonant, unless `lexicon.tsv` has the word. It cannot be told apart from the past in "düzeldi" | öğretmendi | `øːɾetmendˈi` | `øːɾetmˈendi` |
| `-DIr`, with the same exception | hastadır | `hastadˈɯɾ` | `hastˈadɯɾ` |
| `-mAdAn` of verbs that are not in `lexicon.tsv`. In "uygulamadan" it is a noun | bakmadan | `bakmadˈan` | `bˈakmadan` |
| `-sIn` for "you are". It cannot be told apart from "gelsin" | güzelsin | `ɟyzelsˈin` | `ɟyzˈelsin` |
| `-Im` for "I" behind a consonant. It cannot be told apart from "my" | geleceğim | `ɟeledʒejˈim` | `ɟeledʒˈejim` |
| Adverbs with `-CA`, unless `lexicon.tsv` has the adverb or its adjective | hızlıca | `hɯzɫɯdʒˈa` | `hɯzɫˈɯdʒa` |
| Loanwords that are not in `lexicon.tsv` and keep a stress of their own | fabrika | `fabɾikˈa` | `fabɾˈika` |

A place and an ordinary word can have the same letters: "Ordu" and "ordu" (army), "Ağrı" and "ağrı" (pain), and also "Aydın", "Tokat", "Uşak", "Konak", "Bodrum", "Levent", "Taksim" and "Fatih". Stress is assigned to the lowercase word, so both are stressed like the place. Forms that only the ordinary word has, such as "ordusu" and "ağrısı", are listed in `place_names.tsv` and are right.

## Android

When Wrenvox is updated, apps that are already running lose their connection to it. Organic Maps on the T8 (Android 10) then stayed silent until it was restarted.
