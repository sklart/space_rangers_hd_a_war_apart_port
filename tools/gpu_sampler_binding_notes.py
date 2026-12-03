from pathlib import Path
import hashlib,json
root=Path(__file__).resolve().parents[1];out=root/'dist/integrated-e2e516-test-20261124-25'
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
text=(root/'dist/integrated-e2e516-test-20261124-24/README.ru.md').read_text(encoding='utf-8')
text=(text.replace('v24','v25').replace('a34f4d447044222c5984ecd8c792ce57f0123706','bbf9de527b41f71389bc82bbe4e7d394a008d9af')
 .replace('bac0806f8b189c6314e4eacda0cff378ff217871203c51af490799b74efcaeb8','26639b52a803b492f5a134c776ba1355a8d0f32ea8c7aebc58d474ed7e1c0d68'))
text+='\nВ v25 неизменный sampler-набор не привязывается повторно внутри записи GPU-команд; счётчик sampler_bind_reuses доступен в MATRIX_GPU. Корректность и FPS на Switch не проверены.\n'
(out/'README.ru.md').write_text(text,encoding='utf-8')
p=out/'manifest.json';m=json.loads(p.read_text(encoding='utf-8'))
for name in ('port/matrixgame/native-engine/native_camera_motion.hpp','port/matrixgame/native-engine/native_batch_wait_profile.hpp','port/matrixgame/native-engine/native_command_state_cache.hpp','port/matrixgame/native-engine/native_sampler_set_cache.hpp','port/matrixgame/native-engine/native_gpu_upload_arena.hpp','port/matrixgame/native-engine/native_touch_gesture.hpp','tools/matrixgame_full_game_overrides.py','tests/test_matrixgame_command_state_cache.cpp','tests/test_matrixgame_sampler_set_cache.cpp','tests/test_matrixgame_gpu_upload_arena.cpp','tests/test_matrixgame_camera_motion.cpp','tools/archive/e2e516_v25_checks.sh'):
 m['inputs_sha256'][name]=sha(root/name)
p.write_text(json.dumps(m,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
(out/'SHA256SUMS.txt').write_text(''.join(f'{sha(p)}  {p.name}\n' for p in sorted(out.iterdir()) if p.is_file() and p.name!='SHA256SUMS.txt'),encoding='utf-8')
with (root/'reports/windows-reference-rebuild-20261123.ru.md').open('a',encoding='utf-8') as f:
 f.write('''\n\n### v25: повторное использование sampler binding и очистка\n\nНеизменный sampler descriptor set не привязывается повторно в той же записи GPU-команд. Кэш сбрасывается на границах записи, при clear и перед gamma. Адрес набора удерживается только в течение жизни текущей арены; старые правила владения и ожидания сохранены. MATRIX_GPU содержит sampler_bind_reuses.\n\nHost ASan/UBSan и ARM64/QEMU PASS: модель 4096 переходов GPU-state, ключ sampler и retirement, 80 размеров арены и ошибки ожидания, камера. devkitA64 compile/link и NRO structure PASS. Реальная работа GPU и FPS HARDWARE PENDING.\n\nПользователь разрешил удаление старых ненужных сборок. Удалены только 13 NRO неподтверждённых промежуточных v8–v12 и v15–v22; ELF, manifest, контрольные суммы, отчёты и аппаратно проверенные/текущие NRO сохранены. Исторические manifest и SHA256SUMS в удалённых комплектах сохраняются как записи и больше не означают наличие NRO. Учёт: reports/e2e516-intermediate-cleanup-20261124.ru.md.\n\nNRO SHA-256 `26639b52a803b492f5a134c776ba1355a8d0f32ea8c7aebc58d474ed7e1c0d68`, Build ID `bbf9de527b41f71389bc82bbe4e7d394a008d9af`, профиль `integrated-e2e516-test-v25`.\n''')
