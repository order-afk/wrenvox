# Known limitations of v1

## Stress

The rules are in `frontend/src/stress.h`, their data in `frontend/data/stress_suffixes.tsv`, `place_names.tsv` and `lexicon.tsv`. Where no rule applies, the last syllable is stressed. That is wrong in these cases:

| Case | Example | v1 says | Spoken |
|---|---|---|---|
| Consonant + `-la/-le`. It cannot be told apart from "tarla" or "başla" | trenle | `tɾenlˈe` | `tɾˈenle` |
| Copula and `-DIr`, unless they follow `-yla/-yle` | güzeldi, hastaymış | `ɟyzeldˈi` | `ɟyzˈeldi` |
| Negation in any other form than `-mAdI…`, `-mIyor…`, `-mAyAcAk…` and `-mAmIş…` | gelmeden, gelmesin | `ɟelmedˈen` | `ɟˈelmeden` |
| Adverbs with `-CA` that are not in `lexicon.tsv` | güzelce | `ɟyzeldʒˈe` | `ɟyzˈeldʒe` |
| Loanwords that are not in `lexicon.tsv` and keep a stress of their own | metre, banka | `metɾˈe` | `mˈetɾe` |

A province and an ordinary word can have the same letters: "Ordu" and "ordu" (army), "Ağrı" and "ağrı" (pain), and also "Aydın", "Tokat" and "Uşak". Stress is assigned to the lowercase word, so both are stressed like the province. Forms that only the ordinary word has, such as "ordusu" and "ağrısı", are listed in `place_names.tsv` and are right.
