from pathlib import Path
import hashlib,json
root=Path(__file__).resolve().parents[1];out=root/'dist/integrated-e2e516-test-20261124-26'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
text=(root/'dist/integrated-e2e516-test-20261124-25/README.ru.md').read_text(encoding='utf-8')
text=(text.replace('v25','v26').replace('bbf9de527b41f71389bc82bbe4e7d394a008d9af','703fe7db36b3af3faa82eb86de72d2d3d76c90c1')
 .replace('26639b52a803b492f5a134c776ba1355a8d0f32ea8c7aebc58d474ed7e1c0d68','c176e5eac27de344c9ffd40dea427d1f40b11e60fa1ca7a8acd40fd9c8acb8e0'))
text+='\nВ v26 неизменный набор image-дескрипторов переиспользуется и не привязывается повторно внутри записи. Работа GPU и влияние на FPS не проверены на Switch.\n'
(out/'README.ru.md').write_text(text,encoding='utf-8')
p=out/'manifest.json';m=json.loads(p.read_text(encoding='utf-8'))
for name in ('port/matrixgame/native-engine/native_camera_motion.hpp','port/matrixgame/native-engine/native_batch_wait_profile.hpp','port/matrixgame/native-engine/native_command_state_cache.hpp','port/matrixgame/native-engine/native_sampler_set_cache.hpp','port/matrixgame/native-engine/native_image_set_cache.hpp','port/matrixgame/native-engine/native_weak_resource_cache.hpp','port/matrixgame/native-engine/native_gpu_upload_arena.hpp','port/matrixgame/native-engine/native_touch_gesture.hpp','tools/matrixgame_full_game_overrides.py','tests/test_matrixgame_image_set_cache.cpp','tests/test_matrixgame_command_state_cache.cpp','tests/test_matrixgame_gpu_upload_arena.cpp','tools/archive/e2e516_v26_checks.sh'):
 m['inputs_sha256'][name]=sha(root/name)
p.write_text(json.dumps(m,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
(out/'SHA256SUMS.txt').write_text(''.join(f'{sha(p)}  {p.name}\n' for p in sorted(out.iterdir()) if p.is_file() and p.name!='SHA256SUMS.txt'),encoding='utf-8')
with (root/'reports/windows-reference-rebuild-20261123.ru.md').open('a',encoding='utf-8') as f:
 f.write('''\n\n### v26: повторное использование image descriptor set\n\nВ каждом draw сохранены проверка feedback, получение актуальных resident images и проверка типа по прежнему порядку. Если все восемь образов совпадают по subobject pointer и weak owner, повторно используется ранее записанный в текущую арену набор image descriptors. Каждый packet по-прежнему удерживает свои image owners. Адрес и слабые ключи забываются до retirement арены; при сбое submit/wait арена и packet owners не освобождаются. Если адрес descriptor set неизменен, пропускается повторная команда bindImageDescriptorSet; cache сбрасывается при новой записи, clear и gamma. Барьеры и порядок draw сохранены. MATRIX_GPU содержит image_set_reuses и image_bind_reuses.\n\nHost ASan/UBSan и ARM64/QEMU PASS: 256 масок image, замена и срок жизни, alias с общим owner, отмена при retirement, модель состояний, 2048 загрузок с удержанием sampler/image set при ошибке очереди. devkitA64 compile/link и структура NRO PASS; реальное GPU, изображение и производительность HARDWARE PENDING.\n\nNRO SHA-256 `c176e5eac27de344c9ffd40dea427d1f40b11e60fa1ca7a8acd40fd9c8acb8e0`, Build ID `703fe7db36b3af3faa82eb86de72d2d3d76c90c1`, профиль `integrated-e2e516-test-v26`.\n''')
