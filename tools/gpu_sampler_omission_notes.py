from pathlib import Path
import hashlib,json
root=Path(__file__).resolve().parents[1];out=root/'dist/integrated-e2e516-test-20261124-28'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
text=(root/'dist/integrated-e2e516-test-20261124-27/README.ru.md').read_text(encoding='utf-8')
text=(text.replace('v27','v28').replace('94050fa21c8ebc7793026551398317d440b99f20','0041cad9fe11943ddc053a6ae9b316a6f084ade1')
 .replace('3bec288df457f772852fac998d5d31022e5504ed2c92d2ebb24738c08b6c2242','dd6eedd2a2f8b9e561bae6ec005cd063c73578256cf9509282677cd49ccd3aca'))
text+='\nВ v28 при повторном использовании sampler-набора участок под него не резервируется; счётчик sampler_slices_omitted доступен в MATRIX_GPU. Корректность GPU и FPS на Switch не проверены.\n'
(out/'README.ru.md').write_text(text,encoding='utf-8')
p=out/'manifest.json';m=json.loads(p.read_text(encoding='utf-8'))
for name in ('port/matrixgame/native-engine/native_camera_motion.hpp','port/matrixgame/native-engine/native_batch_wait_profile.hpp','port/matrixgame/native-engine/native_command_state_cache.hpp','port/matrixgame/native-engine/native_sampler_set_cache.hpp','port/matrixgame/native-engine/native_image_set_cache.hpp','port/matrixgame/native-engine/native_gpu_upload_arena.hpp','port/matrixgame/native-engine/native_draw_upload.hpp','port/matrixgame/native-engine/native_touch_gesture.hpp','tools/matrixgame_full_game_overrides.py','tests/test_matrixgame_sampler_omission.cpp','tests/test_matrixgame_sampler_set_cache.cpp','tests/test_matrixgame_gpu_upload_arena.cpp','tools/archive/e2e516_v28_checks.sh'):
 m['inputs_sha256'][name]=sha(root/name)
p.write_text(json.dumps(m,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
(out/'SHA256SUMS.txt').write_text(''.join(f'{sha(p)}  {p.name}\n' for p in sorted(out.iterdir()) if p.is_file() and p.name!='SHA256SUMS.txt'),encoding='utf-8')
with (root/'reports/windows-reference-rebuild-20261123.ru.md').open('a',encoding='utf-8') as f:
 f.write('''\n\n### v28: отсутствие лишнего sampler-среза\n\nПри совпадении sampler-набора в текущей арене новый draw не резервирует для него 256 байт и ссылается на ранее заполненный набор; при его смене или retirement арены выделяется и заполняется новый срез. После drain layout пересчитывается с местом под первый sampler. API неразмещённого sampler не позволяет читать или записывать соответствующую область; перенаправление при перемещении владельца проверено. При неожиданном retirement во время подготовки выполняется защитный отказ. MATRIX_GPU содержит sampler_slices_omitted.\n\nHost ASan/UBSan и ARM64/QEMU PASS: 80 сочетаний sizes, 6000 синтетических draw, 5950 reuse, 2 границы пакета, 1523200 байт менее выделено при данных теста; совпадение записанных sampler/index/vertex/image данных, смена набора, отсутствие обращений к незарезервированному диапазону и move. Также прошли тесты GPU-арены и ключа sampler. devkitA64 compile/link и структура NRO PASS; реальное число заполнений арены, изображение, GPU и FPS HARDWARE PENDING.\n\nNRO SHA-256 `dd6eedd2a2f8b9e561bae6ec005cd063c73578256cf9509282677cd49ccd3aca`, Build ID `0041cad9fe11943ddc053a6ae9b316a6f084ade1`, профиль `integrated-e2e516-test-v28`.\n''')
