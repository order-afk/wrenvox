"""Run with: pytest tools/test_piper_map.py -v

Install the module first: pip install ./frontend/python. The tests read the config of the Piper voice from
bench/out/models. If it is not there, the first run downloads the voice (67 MB). No test runs the model.
"""
import ast
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import wave
from hashlib import sha256
from pathlib import Path
from types import SimpleNamespace

import numpy as np
import pytest
from wrenvox_frontend import Frontend

import piper_listen
from golden_report import read_golden
from piper_listen import fetch_piper, main, piper_clauses, piper_ids, piper_phone, piper_symbols, read_map, write_wav

REPO = Path(__file__).resolve().parents[1]
DATA = REPO / "frontend/data"
MODELS = REPO / "bench/out/models"
FRONTEND = Frontend(DATA)

MODIFIERS = ["ˈ", "ː"]
MARKS = [",", ".", "?", "!"]

# What the project owner listens to before the task is done.
LISTENING_SET = [
    "200 m sonra 2. çıkıştan çıkın.",
    "1,5 km sonra sağdan devam edin.",
    "0,5 km sonra köprüden geçin.",
    "Yüz metre sonra D-100; Ankara Caddesi yönünde Sola dönün",
    "Hız sınırı 110 km/h.",
    "Lale Sok. yönünde sola dönün.",
    "1.250,75 TL",
    "-5°C",
    "Son tarih 30.06.2027.",
    "Yarın 10:00'da görüşürüz.",
    "Fatih Mah. 1453. Sok. No: 5",
    "34710 Kadıköy/İstanbul",
    "IV. Murat ve XIX. yüzyıl",
    "ATM'den para çektim.",
    "Şarj oluyor, %85",
    "Hoş geldiniz! Başlayalım mı?",
    "Wi-Fi'ye bağlanın.",
    "Google Play",
    "öğretmensiniz",
    "kâr",
]


def inventory():
    lines = (DATA / "phone_inventory.tsv").read_text(encoding="utf-8").splitlines()
    return [line.split("\t")[0] for line in lines if line and not line.startswith("# ")]


def shape(text):
    """The text with a V for each vowel and a C for each consonant, ours or those of the voice."""
    return re.sub("[^VCˈː,.?! |]", "C", re.sub("[aeɯioøuyœæɛɪɔʊ]", "V", text))


def expected_shape(ipa):
    """The shape of what the voice gets, from what to_ipa writes. Everything that changes on the way is listed here."""
    vowels = "aeɯioøuy"
    # A period where there is no mark at the end, and a new clause behind each mark
    ipa = re.sub("(?<=[^,.?!])$", ".", ipa)
    ipa = re.sub("([,.?!]) ", r"\1 | ", ipa)
    # iki yüz is one word, and mi has no stress behind another word.
    ipa = re.sub("(?<![^ ])(icˈi|ˈytʃ|dˈøɾt|bˈeʃ|aɫtˈɯ|jedˈi|secˈiz|dokˈuz) jˈyz(?![^ ,.?!])", r"\1jyz", ipa)
    ipa = re.sub("(?<=[^|,.?!] )mˈ([ɯiuy])(?![^ ,.?!])", r"m\1", ipa)
    # A word of one vowel has no stress.
    ipa = re.sub(f"(?<![^ ])ˈ([{vowels}]ː?)(?![^ ,.?!])", r"\1", ipa)
    # A j between c and a or u, and a ː between two different vowels
    ipa = re.sub("c(?=ˈ?[au])", "cj", ipa)
    return shape(re.sub(f"([{vowels}])(?=ˈ?(?!\\1)[{vowels}])", r"\1ː", ipa))


def spoken(text, piper_map, between=" "):
    """What the voice gets for a text, with a | between two clauses."""
    clauses = piper_clauses(FRONTEND.process(text))
    return " | ".join(between.join(piper_symbols(clause, piper_map)) for clause in clauses)


def spoken_ids(text, piper_map, id_map):
    return [piper_ids(clause, piper_map, id_map) for clause in piper_clauses(FRONTEND.process(text))]


def approved_rows():
    categories, problems = read_golden(REPO / "frontend/tests/golden")
    assert problems == []
    return [row for rows in categories.values() for row in rows if row.approved == "y"]


@pytest.fixture(autouse=True)
def no_onnxruntime(monkeypatch):
    """Makes `import onnxruntime` fail, so that no test can load the model."""
    monkeypatch.setitem(sys.modules, "onnxruntime", None)


@pytest.fixture(scope="session")
def piper_map():
    return read_map(REPO / "tools/piper_map.tsv")


@pytest.fixture(scope="session")
def config():
    return json.loads(fetch_piper(MODELS)[1].read_text(encoding="utf-8"))


@pytest.fixture
def id_map(config):
    return config["phoneme_id_map"]


# --- The table ---


def test_every_symbol_of_the_frontend_has_a_mapping_and_nothing_else_has(piper_map):
    assert len(inventory()) == 31
    assert set(piper_map) == {*inventory(), *MODIFIERS, *MARKS}
    assert len(piper_map) == 37


def test_every_target_is_a_symbol_of_the_voice(piper_map, id_map):
    unknown = {symbol: target for symbol, targets in piper_map.items() for target in targets if target not in id_map}
    assert unknown == {}


def test_g_is_the_ipa_letter_that_the_voice_was_trained_with(piper_map, id_map):
    # The ASCII letter has an id too, but the voice never saw it in training.
    assert piper_map["\u0261"] == ["\u0261"]
    assert id_map["\u0261"] == [66]
    assert "\u0067" not in sum(piper_map.values(), [])


def test_affricates_are_two_symbols_of_the_voice(piper_map):
    assert piper_map["dʒ"] == ["d", "ʒ"]
    assert piper_map["tʃ"] == ["t", "ʃ"]


def test_front_vowels_and_the_palatal_k_follow_the_training_data(piper_map):
    # For this voice œ is ö, while ø is a short ü. It heard c in very few words.
    assert piper_map["ø"] == ["œ"]
    assert piper_map["c"] == ["k"]


def test_every_symbol_that_depends_on_its_neighbors_is_one_of_the_voice(id_map):
    assert [symbol for symbol in "jrɾɪøɛæɔʊː" if symbol not in id_map] == []


def test_a_map_can_have_comments_blank_lines_and_empty_targets(tmp_path):
    path = tmp_path / "map.tsv"
    path.write_bytes("# Comment\twith a tab\r\n\r\ntʃ\tt ʃ\r\nː\t\r\n".encode())
    assert read_map(path) == {"tʃ": ["t", "ʃ"], "ː": []}


@pytest.mark.parametrize("line, problem", [
    ("a", "2 columns"),
    ("a\ta\t", "2 columns"),
    ("\ta", "empty"),
    ("e\te", "twice"),
    ("a\ta  b", "one space"),
    ("a\t a", "one space"),
    ("a\ta ", "one space"),
])
def test_a_bad_row_of_a_map_is_named(tmp_path, line, problem):
    path = tmp_path / "map.tsv"
    path.write_text(f"# Comment\ne\te\n{line}\n", encoding="utf-8")
    with pytest.raises(ValueError, match=f"map.tsv:3: .*{problem}"):
        read_map(path)


# --- Words to ids ---


def test_ids_have_a_pad_after_each_symbol_and_a_frame(piper_map, id_map):
    # ^ _ k _ j _ ˈ _ a _ ː _ r _ . _ $
    assert spoken_ids("kâr", piper_map, id_map) == [[1, 0, 23, 0, 22, 0, 120, 0, 14, 0, 122, 0, 30, 0, 10, 0, 2]]


def test_ids_of_words_with_stress_length_affricates_and_marks(piper_map, id_map):
    # dˈaː, | tʃˈɔk ɟˈɛtʃ!
    clauses = spoken_ids("Dağ, çok geç!", piper_map, id_map)
    assert [ids[2:-1:2] for ids in clauses] == [
        [17, 120, 14, 122, 8], [32, 96, 120, 54, 23, 3, 64, 120, 61, 32, 96, 4]]
    for ids in clauses:
        assert ids[:2] == [1, 0] and ids[-1] == 2
        assert set(ids[3:-1:2]) == {0}


@pytest.mark.parametrize("text, symbols", [
    # What the project owner heard as distorted, with the symbols that the voice was trained with
    ("köprüden", "k œ p r y d ˈ æ n"),
    ("sokağı", "s o k a ː ˈ ɯ"),
    ("-5°C", "ɛ k s ˈ ɪ   b ˈ ɛ ʃ   d e ɾ e d ʒ ˈ ɛ"),
    ("yüzyıl", "j ø z j ˈ ɯ ɫ"),
    ("seksen", "s ɛ k s ˈ æ n"),
    ("kâr", "k j ˈ a ː r"),
    # A palatal k before a and u, but not before a consonant
    ("sükûnet", "s y k j u n ˈ ɛ t"),
    ("dükkân", "d ø k k j ˈ a n"),
    ("kâğıt", "k j a ː ˈ ɯ t"),
    # ɾ only between two vowels
    ("para", "p a ɾ ˈ a"),
    ("rol", "r ˈ ɔ l"),
    ("mert", "m ˈ æ r t"),
    # ː between two different vowels, but not between two equal ones
    ("soğuk", "s o ː ˈ ʊ k"),
    ("saatte", "s a a t t ˈ ɛ"),
    ("ağaç", "a ˈ a t ʃ"),
    # e before r, l, m and n of the same syllable, and before those of the next one
    ("gel", "ɟ ˈ æ l"),
    ("hem", "h ˈ æ m"),
    ("yerel", "j e ɾ ˈ æ l"),
    # The last vowel of a word and one before two consonants
    ("yol", "j ˈ ɔ ɫ"),
    ("kuş", "k ˈ ʊ ʃ"),
    ("iki", "i k ˈ ɪ"),
    # A long vowel stays as it is.
    ("öğretmensiniz", "œ ː ɾ ɛ t m ˈ æ n s i n ɪ z"),
    ("resmî", "r ɛ s m ˈ i ː"),
    ("düğ", "d ˈ y ː"),
    ("doğ", "d ˈ o ː"),
    ("tuğ", "t ˈ u ː"),
])
def test_symbols_depend_on_their_neighbors_in_the_word(piper_map, text, symbols):
    # Three spaces are a space between two words. The period is that of a text without a mark at its end.
    assert spoken(text, piper_map) == f"{symbols} ."


@pytest.mark.parametrize("symbol", ["ɾ", "n", "l", "ɫ", "m"])
def test_e_is_open_before_these_consonants(piper_map, symbol):
    # The frontend writes no ɫ behind an e of the same syllable, but a row of lexicon.tsv could.
    e = SimpleNamespace(symbol="e", vowel=True, is_long=False)
    consonant = SimpleNamespace(symbol=symbol, vowel=False, is_long=False)
    assert piper_phone([e, consonant], 0, piper_map) == ["æ"]
    assert piper_phone([e, consonant, consonant], 0, piper_map) == ["æ"]
    assert piper_phone([e, consonant, e], 0, piper_map) == ["e"]


def test_a_neighbor_in_another_word_does_not_count(piper_map):
    # Both words end like in front of a pause: with r and not ɾ, and without a ː.
    assert spoken("var ılık", piper_map) == "v ˈ a r   ɯ ɫ ˈ ɯ k ."
    assert spoken("para ılık", piper_map) == "p a ɾ ˈ a   ɯ ɫ ˈ ɯ k ."


def test_the_map_decides_what_stands_in_front_of_the_j(piper_map):
    # To compare c j with k j by ear, another map is enough.
    assert spoken("kâr", piper_map | {"c": ["c"]}) == "c j ˈ a ː r ."


@pytest.mark.parametrize("text, symbols", [
    ("Dur Я. Dön", "dˈʊr. | dˈœn."),  # The mark of a word without phones moves to the word before it,
    ("Dur, Я. Dön", "dˈʊr, | dˈœn."),  # unless that one has a mark of its own
    ("Dur Я? Я! Dön", "dˈʊr? | dˈœn."),
    ("Я. Dön", "dˈœn."),  # or there is none.
    ("Ankara - İzmir", "ˈankaɾa ˈɪzmɪr."),
    ("Dur! Kâr mı, zarar mı?", "dˈʊr! | kjˈaːr mɯ, | zaɾˈar mɯ?"),
    ("Я.", ""),
    ("", ""),
])
def test_a_clause_ends_with_its_mark_and_has_no_gaps(piper_map, text, symbols):
    assert spoken(text, piper_map, between="") == symbols
    assert shape(symbols) == expected_shape(FRONTEND.to_ipa(text))


@pytest.mark.parametrize("text, symbols", [
    # Without a mark at the end, the voice swallows the last sound.
    ("IV. Murat ve XIX. yüzyıl", "dœrdøndʒˈø muɾˈat vˈɛ ˈɔn dokuzʊndʒˈʊ jøzjˈɯɫ."),
    ("Google Play", "ɡˈuɡɯɫ plˈɛj."),
    ("Dur! Dön", "dˈʊr! | dˈœn."),
    ("Dur, dön", "dˈʊr, | dˈœn."),
    ("Dön Я", "dˈœn."),
    ("200", "ikˈijøz."),
    # A mark that is there stays alone.
    ("Dön.", "dˈœn."),
    ("Dön?", "dˈœn?"),
    ("Dön!", "dˈœn!"),
    ("Dön,", "dˈœn,"),
    ("Dön Я?", "dˈœn?"),
])
def test_a_text_without_a_mark_at_its_end_gets_a_period(piper_map, text, symbols):
    assert spoken(text, piper_map, between="") == symbols


@pytest.mark.parametrize("text, symbols", [
    ("ATM'den para çektim.", "a   t ˈ ɛ   m ˈ e d æ n   p a ɾ ˈ a   t ʃ ɛ k t ˈ ɪ m ."),
    ("a te meden", "a   t ˈ ɛ   m e d ˈ æ n ."),
    ("İETT", "ɪ   ɛ   t ˈ ɛ   t ˈ ɛ ."),
    ("E-5'ten", "ɛ   b ɛ ʃ t ˈ æ n ."),
    ("U dönüşü", "ʊ   d œ n y ʃ ˈ ø ."),
    # Alone and at the end of a clause too
    ("O", "ɔ ."),
    ("Dur, o!", "d ˈ ʊ r , | ɔ !"),
    # Another phone in the word, in front of the vowel or behind it
    ("su", "s ˈ ʊ ."),
    ("ay", "ˈ a j ."),
    ("ağa", "a ˈ a ."),
])
def test_a_word_of_one_vowel_has_no_stress(piper_map, text, symbols):
    assert spoken(text, piper_map) == symbols


@pytest.mark.parametrize("text, symbols", [
    ("Kâr mı", "k j ˈ a ː r   m ɯ ."),
    ("Geldin mi?", "ɟ æ l d ˈ ɪ n   m ɪ ?"),
    ("Bu mu?", "b ˈ ʊ   m ʊ ?"),
    ("Gördün mü?", "ɟ œ r d ˈ ø n   m ø ?"),
    ("BU MU?", "b ˈ ʊ   m ʊ ?"),
    ("Kar Mı", "k ˈ a r   m ɯ ."),
    # Alone or at the beginning of a clause, a word needs its stress.
    ("mı", "m ˈ ɯ ."),
    ("Dur, mu", "d ˈ ʊ r , | m ˈ ʊ ."),
    # Another form of it
    ("Hazır mısın", "h a z ˈ ɯ r   m ˈ ɯ s ɯ n ."),
])
def test_the_question_particle_has_no_stress_behind_a_word(piper_map, text, symbols):
    assert spoken(text, piper_map) == symbols


@pytest.mark.parametrize("text, symbols", [
    ("200", "i k ˈ i j ø z ."),
    ("300", "ˈ ø t ʃ j ø z ."),
    ("400", "d ˈ œ r t j ø z ."),
    ("500", "b ˈ ɛ ʃ j ø z ."),
    ("600", "a ɫ t ˈ ɯ j ø z ."),
    ("700", "j e d ˈ i j ø z ."),
    ("800", "s e k ˈ ɪ z j ø z ."),
    ("900", "d o k ˈ ʊ z j ø z ."),
    ("İKİ YÜZ", "i k ˈ i j ø z ."),
    ("Üç Yüz", "ˈ ø t ʃ j ø z ."),
    # What is around it stays as it is.
    ("1200 m.", "b ˈ ɪ n   i k ˈ i j ø z   m ˈ ɛ t r ɛ ."),
    ("200, 300", "i k ˈ i j ø z , | ˈ ø t ʃ j ø z ."),
    ("200 mü?", "i k ˈ i j ø z   m ø ?"),
    # No digit in front of yüz, a mark between them, or another word than yüz
    ("Yüz metre", "j ˈ ø z   m ˈ ɛ t r ɛ ."),
    ("1100", "b ˈ ɪ n   j ˈ ø z ."),
    ("iki, yüz", "i k ˈ ɪ , | j ˈ ø z ."),
    ("iki yüzyıl", "i k ˈ ɪ   j ø z j ˈ ɯ ɫ ."),
    ("iki yüzde", "i k ˈ ɪ   j ø z d ˈ ɛ ."),
])
def test_the_hundreds_are_one_word(piper_map, text, symbols):
    assert spoken(text, piper_map) == symbols


def test_a_symbol_that_maps_to_nothing_is_left_out(piper_map, id_map):
    short = piper_map | {"ː": []}
    assert spoken("dağ", short) == "d ˈ a ."
    assert spoken_ids("dağ", short, id_map) == [[1, 0, 17, 0, 120, 0, 14, 0, 10, 0, 2]]


def test_a_symbol_without_a_mapping_is_an_error(piper_map, id_map):
    without = {symbol: targets for symbol, targets in piper_map.items() if symbol != "ɾ"}
    with pytest.raises(ValueError, match="'ɾ' is not in the map"):
        spoken_ids("kâr", without, id_map)
    with pytest.raises(ValueError, match="'☃' is not a symbol of the voice"):
        spoken_ids("kâr", piper_map | {"a": ["☃"]}, id_map)


def test_every_approved_golden_row_can_be_spoken(piper_map, id_map):
    rows = approved_rows()
    assert len(rows) >= 500
    for row in rows:
        clauses = piper_clauses(FRONTEND.process(row.text))
        symbols = [piper_symbols(clause, piper_map) for clause in clauses]
        # Nothing is lost on the way to the voice.
        assert shape(" | ".join(map("".join, symbols))) == expected_shape(row.expected[1]), row.place
        for clause, written in zip(clauses, symbols):
            assert len(piper_ids(clause, piper_map, id_map)) == 2 * len(written) + 3, row.place


def test_the_listening_set_is_approved():
    assert len(set(LISTENING_SET)) == 20
    assert set(LISTENING_SET) <= {row.text for row in approved_rows()}


# --- The voice ---


def test_the_voice_is_the_one_of_the_benchmark():
    # prepare.py cannot be imported here, because it needs onnx and torch.
    tree = ast.parse((REPO / "bench/models/prepare.py").read_text(encoding="utf-8"))
    pinned = {node.targets[0].id: ast.literal_eval(node.value) for node in tree.body
              if isinstance(node, ast.Assign) and node.targets[0].id.startswith("PIPER_")}
    assert set(pinned) == {"PIPER_URL", "PIPER_SHA256", "PIPER_MODEL", "PIPER_CONFIG"}
    assert pinned == {name: getattr(piper_listen, name) for name in pinned}


@pytest.fixture
def archive(tmp_path, monkeypatch):
    """A small archive in place of the published one."""
    path = tmp_path / "voice.tar.bz2"
    with tarfile.open(path, "w:bz2") as tar:
        for name, content in {piper_listen.PIPER_MODEL: b"model", piper_listen.PIPER_CONFIG: b"config"}.items():
            entry = tarfile.TarInfo(name)
            entry.size = len(content)
            tar.addfile(entry, io.BytesIO(content))
    monkeypatch.setattr(piper_listen, "PIPER_URL", path.as_uri())
    monkeypatch.setattr(piper_listen, "PIPER_SHA256", sha256(path.read_bytes()).hexdigest())
    return path


@pytest.mark.parametrize("present", [[], ["piper.onnx"], ["piper.onnx.json"]], ids=["none", "model", "config"])
def test_a_missing_file_of_the_voice_is_downloaded(tmp_path, archive, present):
    models = tmp_path / "models"
    models.mkdir()
    for name in present:
        (models / name).write_bytes(b"old")
    model, voice_config = fetch_piper(models)
    assert (model, voice_config) == (models / "piper.onnx", models / "piper.onnx.json")
    assert (model.read_bytes(), voice_config.read_bytes()) == (b"model", b"config")
    assert sorted(path.name for path in models.iterdir()) == ["piper.onnx", "piper.onnx.json"]


def test_a_voice_that_is_there_is_not_downloaded_again(tmp_path, archive):
    fetch_piper(tmp_path / "models")
    archive.unlink()
    fetch_piper(tmp_path / "models")


def test_a_voice_with_a_wrong_checksum_is_rejected(tmp_path, archive, monkeypatch):
    monkeypatch.setattr(piper_listen, "PIPER_SHA256", "0" * 64)
    with pytest.raises(ValueError, match="SHA-256"):
        fetch_piper(tmp_path / "models")
    assert list((tmp_path / "models").iterdir()) == []


def test_the_module_needs_no_model_library():
    code = ("import sys, piper_listen; "
            "print({'numpy', 'onnx', 'onnxruntime', 'torch'} & set(sys.modules))")
    done = subprocess.run([sys.executable, "-c", code], env=os.environ | {"PYTHONPATH": str(REPO / "tools")},
                          capture_output=True, encoding="utf-8")
    assert (done.stdout, done.returncode) == ("set()\n", 0), done.stderr


# --- The command ---


def read_wav(path):
    with wave.open(str(path)) as wav:
        assert (wav.getnchannels(), wav.getsampwidth(), wav.getcomptype()) == (1, 2, "NONE")
        return wav.getframerate(), np.frombuffer(wav.readframes(wav.getnframes()), "<i2").tolist()


def test_audio_is_clipped_to_16_bits(tmp_path):
    path = tmp_path / "new" / "a.wav"
    write_wav(path, np.array([0, 0.5, 1, 1.5, -1, -7], np.float32), 22050)
    assert read_wav(path) == (22050, [0, 16384, 32767, 32767, -32767, -32767])


def test_audio_that_is_not_finite_is_an_error(tmp_path):
    with pytest.raises(ValueError, match="finite"):
        write_wav(tmp_path / "a.wav", np.array([0, np.nan], np.float32), 22050)
    assert not (tmp_path / "a.wav").exists()


@pytest.fixture
def voice(monkeypatch):
    """Stands in for the model: one sample for each id. Keeps what it was asked for."""
    asked = SimpleNamespace(model=None, scales=None, ids=[])

    def load_voice(model, scales):
        def speak(ids):
            asked.ids.append(ids)
            return np.full(len(ids), 0.5, np.float32)
        asked.model, asked.scales = model, scales
        return speak

    monkeypatch.setattr(piper_listen, "load_voice", load_voice)
    return asked


def test_one_sentence(tmp_path, voice, piper_map, id_map):
    out = tmp_path / "a.wav"
    assert main(["200 m sonra", "--out", str(out)]) == 0
    ids = spoken_ids("200 m sonra", piper_map, id_map)
    assert voice.ids == ids
    assert voice.model == MODELS / "piper.onnx"
    assert read_wav(out) == (22050, [16384] * len(ids[0]))


@pytest.mark.parametrize("options, sentence, clause", [
    ([], 4410, 2205),  # 0.2 s and 0.1 s of 22050 Hz
    (["--sentence-silence", "0.5", "--clause-silence", "0"], 11025, 0),
])
def test_there_is_silence_between_two_clauses_but_not_around_them(tmp_path, voice, options, sentence, clause):
    out = tmp_path / "a.wav"
    assert main(["Dur! Kâr mı, zarar mı? Dön. Ali", "--out", str(out), *options]) == 0
    stop, profit, loss, turn, name = ([16384] * len(ids) for ids in voice.ids)
    assert read_wav(out)[1] == [
        *stop, *[0] * sentence, *profit, *[0] * clause, *loss, *[0] * sentence, *turn, *[0] * sentence, *name]


@pytest.mark.parametrize("text", ["Dur!", "Dur,", "Dur. 👍", "👍 Dur."])
def test_one_clause_gets_no_silence(tmp_path, voice, text):
    out = tmp_path / "a.wav"
    assert main([text, "--out", str(out)]) == 0
    assert read_wav(out)[1] == [16384] * len(voice.ids[0])


def test_a_text_can_start_with_a_minus(tmp_path, voice):
    assert main(["--out", str(tmp_path / "a.wav"), "--", "-5°C"]) == 0
    assert len(voice.ids) == 1


def test_the_scales_are_those_of_the_config_unless_they_are_given(tmp_path, voice):
    out = ["--out", str(tmp_path / "a.wav")]
    assert main(["kâr", *out]) == 0
    assert voice.scales == [0.667, 1, 0.8]  # noise_scale, length_scale, noise_w
    assert main(["kâr", *out, "--length-scale", "1.5"]) == 0
    assert voice.scales == [0.667, 1.5, 0.8]
    assert main(["kâr", *out, "--noise-scale", "0", "--noise-w", "0.1"]) == 0
    assert voice.scales == [0, 1, 0.1]


def test_another_map_other_tables_and_another_model(tmp_path, voice, config):
    models = tmp_path / "models"
    models.mkdir()
    (models / "piper.onnx").write_bytes(b"model")
    (models / "piper.onnx.json").write_text(
        json.dumps(config | {"audio": {"sample_rate": 16000}}), encoding="utf-8")
    data = shutil.copytree(DATA, tmp_path / "data")
    units = data / "units.tsv"
    units.write_text(units.read_text(encoding="utf-8").replace("\tmetre\t", "\tkâr\t"), encoding="utf-8")
    table = tmp_path / "map.tsv"
    table.write_text((REPO / "tools/piper_map.tsv").read_text(encoding="utf-8").replace("b\tb\n", "b\tp\n"),
                     encoding="utf-8")
    out = tmp_path / "a.wav"
    options = ["--model-dir", str(models), "--data-dir", str(data), "--map", str(table)]
    assert main(["5 m", "--out", str(out), *options]) == 0
    assert voice.ids[0][2:-1:2] == [28, 120, 61, 96, 3, 23, 22, 120, 14, 122, 30, 10]  # pˈɛʃ kjˈaːr.
    assert voice.model == models / "piper.onnx"
    assert read_wav(out)[0] == 16000


@pytest.mark.parametrize("text", ["", "  ", "👍", "-", "Я."])
def test_a_text_without_a_spoken_word_is_an_error(tmp_path, voice, capsys, text):
    out = tmp_path / "a.wav"
    assert main(["--out", str(out), "--", text]) == 1
    assert f"no word to speak in {text!r}" in capsys.readouterr().err
    assert not out.exists()


def test_a_list_of_sentences(tmp_path, voice, piper_map):
    texts = tmp_path / "list.txt"
    texts.write_text("# Comment\n\nGeldin mi?\n  \n200\tm\n#5\nDur, dön.\n", encoding="utf-8")
    out = tmp_path / "out"
    assert main(["--batch", str(texts), "--out-dir", str(out)]) == 0
    assert sorted(path.name for path in out.iterdir()) == ["01.wav", "02.wav", "03.wav", "04.wav", "index.tsv"]
    assert [read_wav(out / f"0{n}.wav")[1] for n in (1, 2, 3)] == [[16384] * len(ids) for ids in voice.ids[:3]]
    rows = [line.split("\t") for line in (out / "index.tsv").read_text(encoding="utf-8").splitlines()
            if not line.startswith("# ")]
    assert rows == [
        ["01.wav", "Geldin mi?", "Geldin mi?", "ɟeldˈin mˈi?", "ɟældˈɪn mɪ?"],
        ["02.wav", "200 m", "iki yüz metre", "icˈi jˈyz mˈetɾe", "ikˈijøz mˈɛtrɛ."],
        ["03.wav", "#5", FRONTEND.normalize("#5"), FRONTEND.to_ipa("#5"), spoken("#5", piper_map, between="")],
        ["04.wav", "Dur, dön.", "Dur, dön.", "dˈuɾ, dˈøn.", "dˈʊr, | dˈœn."],
    ]


def test_file_names_sort_like_the_list(tmp_path, voice):
    texts = tmp_path / "list.txt"
    texts.write_text("kâr\n" * 100, encoding="utf-8")
    assert main(["--batch", str(texts), "--out-dir", str(tmp_path / "out")]) == 0
    names = sorted(path.name for path in (tmp_path / "out").glob("*.wav"))
    assert (names[0], names[-1], len(names)) == ("001.wav", "100.wav", 100)


def test_a_bad_line_stops_the_list_before_any_file_is_written(tmp_path, voice, capsys):
    texts = tmp_path / "list.txt"
    texts.write_text("kâr\n\n👍\n", encoding="utf-8")
    assert main(["--batch", str(texts), "--out-dir", str(tmp_path / "out")]) == 1
    assert "list.txt:3: no word to speak in '👍'" in capsys.readouterr().err
    assert not (tmp_path / "out").exists()


def test_a_list_without_sentences_is_an_error(tmp_path, voice, capsys):
    texts = tmp_path / "list.txt"
    texts.write_text("# Comment\n", encoding="utf-8")
    assert main(["--batch", str(texts), "--out-dir", str(tmp_path / "out")]) == 1
    assert "list.txt: no sentences" in capsys.readouterr().err


@pytest.mark.parametrize("option, name", [("--batch", "list.txt"), ("--map", "map.tsv"), ("--data-dir", "units.tsv")])
def test_a_missing_file_is_named(tmp_path, voice, capsys, option, name):
    arguments = {"--batch": ["--batch", str(tmp_path / name), "--out-dir", str(tmp_path)],
                 "--map": ["kâr", "--out", str(tmp_path / "a.wav"), "--map", str(tmp_path / name)],
                 "--data-dir": ["kâr", "--out", str(tmp_path / "a.wav"), "--data-dir", str(tmp_path)]}[option]
    assert main(arguments) == 1
    assert name in capsys.readouterr().err


@pytest.mark.parametrize("arguments", [
    [],
    ["kâr"],
    ["--out", "a.wav"],
    ["kâr", "--out-dir", "out"],
    ["kâr", "--out", "a.wav", "--out-dir", "out"],
    ["--batch", "list.txt"],
    ["--batch", "list.txt", "--out", "a.wav"],
    ["kâr", "--batch", "list.txt", "--out-dir", "out"],
    ["kâr", "--out", "a.wav", "--length-scale", "0"],
    ["kâr", "--out", "a.wav", "--noise-w", "-1"],
    ["kâr", "--out", "a.wav", "--noise-scale", "nan"],
    ["kâr", "--out", "a.wav", "--sentence-silence", "-1"],
    ["kâr", "--out", "a.wav", "--clause-silence", "inf"],
], ids=" ".join)
def test_wrong_arguments_are_rejected(arguments, voice, capsys, tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)
    with pytest.raises(SystemExit) as stopped:
        main(arguments)
    assert stopped.value.code == 2
    assert list(tmp_path.iterdir()) == []
