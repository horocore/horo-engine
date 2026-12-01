"""Collect conservative Physics inputs from the actual configured compilation database.

The profile is emitted by the owning CMake integration. This collector never
invents compiler/ABI/build facts, imports another build's recipes, or qualifies
the loaded process image. It hashes the public headers visible to the native
Physics compile recipes, including headers behind inactive preprocessor paths.
"""
import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess

from generate_physics_state_build_facts import atomic_write, canonical, require

SUFFIXES = {'.c', '.cc', '.cpp', '.cxx', '.h', '.hh', '.hpp', '.hxx', '.inl', '.ipp', '.tpp'}
PROFILE_KEYS = {'version', 'sourceRoot', 'buildRoot', 'joltRoot', 'solver', 'physics', 'platform'}
PHYSICS_TARGETS = ('HoroPhysicsAuthoring', 'HoroPhysicsModel', 'HoroPhysicsCollision', 'HoroPhysics')
TARGETS = (*PHYSICS_TARGETS, 'Jolt')
MODEL_SCENE_SOURCES = {'src/runtime/scene/PhysicsSceneComponents.cpp',
                       'src/runtime/scene/CharacterSceneComponents.cpp'}
INCLUDE_OPTIONS = ('-isystem', '-iquote', '-idirafter', '-I',
                   '/external:I', '-external:I', '/I')


def read_bounded(path, maximum=16 * 1024 * 1024):
    require(path.is_file() and path.stat().st_size <= maximum, 'Missing/oversized configured input: ' + str(path))
    return json.loads(path.read_text())


def actual_source(entry):
    path = Path(entry['file'])
    return (Path(entry['directory']) / path).resolve(strict=True)


def target_name(entry, arguments):
    candidate = entry.get('output', '') + ' ' + ' '.join(arguments)
    matches = [name for name in TARGETS if 'CMakeFiles/' + name + '.dir/' in candidate.replace('\\', '/')]
    require(len(matches) <= 1, 'Ambiguous actual target recipe')
    return matches[0] if matches else None


def normalize_recipe(arguments, roots):
    output = []
    skip = False
    for argument in arguments:
        if skip:
            skip = False
            continue
        if argument in {'-o', '-MF', '-MT', '-MQ'}:
            skip = True
            continue
        require(not argument.startswith('@'), 'Response-file recipe requires an explicit supported parser')
        if argument.startswith(('/Fo', '/Fd')):
            continue
        normalized = argument
        for path, label in roots:
            normalized = normalized.replace(str(path), label)
            normalized = normalized.replace(str(path).replace('\\', '/'), label)
        output.append(normalized)
    require(not skip and bool(output), 'Truncated actual compiler arguments')
    return canonical(output).decode()


def source_inventory(root, prefix):
    require(root.is_dir(), 'Missing genuine source root: ' + str(root))
    return [{'identity': prefix + '/' + str(path.relative_to(root)).replace('\\', '/'), 'path': str(path)}
            for path in sorted(root.rglob('*')) if path.is_file() and path.suffix.lower() in SUFFIXES]


def required_input(path, identity):
    require(path.is_file(), 'Missing owning build input: ' + str(path))
    return {'identity': identity, 'path': str(path)}


def include_directories(arguments, directory):
    remaining = iter(arguments[1:])
    for argument in remaining:
        for option in INCLUDE_OPTIONS:
            if not argument.startswith(option):
                continue
            value = argument[len(option):] or next(remaining, '')
            require(bool(value), 'Truncated compiler include directory')
            yield directory / value
            break


def public_header_inputs(include_dirs, source, build):
    public = source / 'include/Horo'
    staged = (build / 'target-includes').resolve()
    files = {}
    memberships = set()
    for root in sorted(include_dirs):
        if public.is_relative_to(root):
            inventory = source_inventory(public, 'engine/include/Horo')
            membership = staged / 'public-headers.txt'
        elif root.is_relative_to(public):
            inventory = source_inventory(root, 'engine/' + root.relative_to(source).as_posix())
            membership = staged / 'public-headers.txt'
        elif root.name == 'public' and root.parent.parent == staged:
            visible = root / 'Horo'
            inventory = [required_input(public / path.relative_to(visible),
                                        'engine/include/Horo/' + path.relative_to(visible).as_posix())
                         for path in sorted(visible.rglob('*')) if path.is_file() and path.suffix.lower() in SUFFIXES]
            require(bool(inventory), 'Empty configured Horo include root: ' + str(root))
            membership = root.parent / 'public-headers.txt'
        else:
            continue
        require(membership.is_file(), 'Missing configured public header membership: ' + str(membership))
        memberships.add(membership)
        files.update((entry['identity'], entry) for entry in inventory)
    require(bool(files), 'Missing public headers in configured Physics include roots')
    return list(files.values()), memberships


def effective_facts(profile, solver_recipes, physics_recipes, platform_recipes):
    """Bind effective policies to real recipes rather than caller-supplied labels."""
    solver = dict(profile['solver'], effectiveOptions={'recipes': sorted(solver_recipes)})
    physics = dict(profile['physics'], compilePolicy={
        'recipes': sorted(physics_recipes)})
    platform = dict(profile['platform'], codegen={'recipes': sorted(platform_recipes)})
    return solver, physics, platform


def windows_arguments(command, exporter, directory):
    """Use the configured MSVC CRT, not CommandLineToArgvW or a POSIX approximation.

    subprocess passes this original string as lpCommandLine while executable
    selects only our inert wmain exporter. The compiler is never executed.
    """
    require(isinstance(command, str) and command and '\0' not in command, 'Invalid Windows compilation command')
    require(len(command.encode('utf-16-le')) <= 65_532, 'Oversized Windows compilation command')
    require(exporter is not None, 'Windows recipes require same-toolchain argument-array export')
    tool = Path(exporter).resolve(strict=True)
    require(tool.is_file(), 'Missing Windows CRT argument exporter')
    completed = subprocess.run(command, executable=str(tool), cwd=directory, shell=False,
                               stdin=subprocess.DEVNULL, capture_output=True, timeout=10, check=False)
    require(completed.returncode == 0 and len(completed.stdout) <= 1024 * 1024,
            'Windows CRT argument export failed or exceeded its bound')
    arguments = json.loads(completed.stdout)
    require(isinstance(arguments, list) and 0 < len(arguments) <= 32_767, 'Invalid Windows CRT argument array')
    require(all(isinstance(value, str) and '\0' not in value for value in arguments), 'Invalid Windows CRT argument value')
    return arguments


def recipe_arguments(entry, profile, exporter):
    arguments = entry.get('arguments')
    if arguments is not None:
        return arguments
    if os.name != 'nt':
        return shlex.split(entry['command'], posix=True)
    require(profile['platform']['compiler'].startswith('MSVC:'), 'Unsupported Windows compiler argument semantics')
    return windows_arguments(entry['command'], exporter, entry['directory'])


def validate_windows_compiler(arguments, profile):
    """Selected Physics recipes must name the exact configured MSVC compiler, never a guessed wrapper."""
    declared = profile['platform']['compiler'].split(':', 2)
    require(len(declared) == 3 and declared[0] == 'MSVC', 'Unsupported Windows compiler argument semantics')
    require(bool(arguments), 'Missing Windows compiler argument')
    require(Path(arguments[0]).resolve(strict=True) == Path(declared[2]).resolve(strict=True),
            'Windows recipe does not name the configured compiler')


def owned_recipe(entry, target, source, build, jolt):
    require(Path(entry['directory']).resolve(strict=True) == build, 'Recipe belongs to another build')
    path = actual_source(entry)
    owner = jolt if target == 'Jolt' else source / 'src/physics'
    model_scene = is_model_scene_source(target, path, source)
    pch = is_generated_pch_source(target, path, build)
    require(path.is_relative_to(owner) or model_scene or pch, 'Unexpected source owner in Physics target: ' + str(path))
    return path, model_scene, pch


def is_model_scene_source(target, path, source):
    return (target == 'HoroPhysicsModel' and path.is_relative_to(source) and
            path.relative_to(source).as_posix() in MODEL_SCENE_SOURCES)


def is_generated_pch_source(target, path, build):
    return (target == 'Jolt' and path.is_relative_to(build / 'third-party/horo_jolt/CMakeFiles/Jolt.dir') and
            path.name in {'cmake_pch.hxx.cxx', 'cmake_pch.cxx'})


def unrelated_output(entry):
    # Actual CMake output ownership can exclude unrelated rows without launching
    # one CRT process per unrelated translation unit. Missing output stays strict.
    return bool(entry.get('output')) and target_name(entry, []) is None


def select_recipes(database):
    """Keep candidates for native Physics without decoding any compiler command."""
    return sorted((entry for entry in database if not unrelated_output(entry)), key=canonical)


def collect_recipes(profile, database, exporter, source, build, jolt, roots):
    recipes = {name: [] for name in TARGETS}
    model_scene_files, generated_solver_files = {}, {}
    include_flags = set()
    for entry in database:
        if unrelated_output(entry):
            continue
        arguments = recipe_arguments(entry, profile, exporter)
        require(isinstance(arguments, list) and all(isinstance(x, str) for x in arguments), 'Invalid compilation recipe')
        target = target_name(entry, arguments)
        if target is None:
            continue
        if os.name == 'nt':
            validate_windows_compiler(arguments, profile)
        path, model_scene, generated_pch = owned_recipe(entry, target, source, build, jolt)
        if generated_pch:
            generated_solver_files[path.name] = required_input(path, 'jolt-generated/' + path.name)
            header = path.with_name('cmake_pch.hxx')
            generated_solver_files[header.name] = required_input(header, 'jolt-generated/' + header.name)
        if model_scene:
            relative = path.relative_to(source).as_posix()
            model_scene_files[relative] = required_input(path, 'engine/' + relative)
        recipes[target].append(normalize_recipe(arguments, roots))
        if target != 'Jolt':
            include_flags.update(include_directories(arguments, build))
    return recipes, model_scene_files, generated_solver_files, {path.resolve() for path in include_flags}


def collect(profile, database, windows_argv_exporter=None):
    require(set(profile) == PROFILE_KEYS and profile['version'] == 1, 'Unsupported configured Physics profile')
    source = Path(profile['sourceRoot']).resolve(strict=True)
    build = Path(profile['buildRoot']).resolve(strict=True)
    jolt = Path(profile['joltRoot']).resolve(strict=True)
    # CMake recipes may retain a declared symlink spelling (macOS /var) while
    # file ownership resolves its canonical spelling (/private/var). Normalize
    # both exact declared roots; do not guess aliases from arbitrary arguments.
    aliases = {(Path(profile[key]).absolute(), label) for key, label in
               [('sourceRoot', '$SOURCE'), ('buildRoot', '$BUILD'), ('joltRoot', '$JOLT')]}
    aliases.update({(source, '$SOURCE'), (build, '$BUILD'), (jolt, '$JOLT')})
    roots = sorted(aliases, key=lambda item: (-len(str(item[0])), str(item[0])))
    recipes, model_scene_files, generated_solver_files, include_dirs = collect_recipes(
        profile, database, windows_argv_exporter, source, build, jolt, roots)
    require(all(recipes.values()), 'Missing actual native Physics, authoring, model, collision, or Jolt recipes')
    solver_files = source_inventory(jolt / 'Jolt', 'jolt/Jolt')
    solver_files += list(generated_solver_files.values())
    for relative in ['Build/CMakeLists.txt', 'LICENSE']:
        solver_files.append(required_input(jolt / relative, 'jolt/' + relative))
    for relative in ['cmake/HoroPhysicsDependency.cmake', 'cmake/patches/HoroJoltConstraintReservation.cmake']:
        solver_files.append(required_input(source / relative, 'engine/' + relative))
    physics_files = source_inventory(source / 'src/physics', 'engine/src/physics')
    physics_files += list(model_scene_files.values())
    physics_files += source_inventory(source / 'src/foundation', 'engine/src/foundation')
    validation = source / 'src/runtime/scene/physics_validation'
    if validation in include_dirs:
        physics_files += source_inventory(validation, 'engine/src/runtime/scene/physics_validation')
    public_headers, memberships = public_header_inputs(include_dirs, source, build)
    physics_files += public_headers
    for relative in ['src/physics/RuntimeTargets.cmake', 'src/physics/ModelTargets.cmake',
                     'src/physics/CollisionTargets.cmake', 'cmake/physics/HoroPhysicsState.cmake']:
        physics_files.append(required_input(source / relative, 'engine/' + relative))
    required_input(build / 'CMakeCache.txt', 'configured/CMakeCache.txt')
    # Cache bytes are not hashed as compatibility identity: cache contains local
    # paths and unrelated options. The authentic platform facts/recipes are the
    # authority; hash only actual compiler ABI helper implementation below.
    platform_files = [required_input(source / 'src/physics/PhysicsStateBuildFacts.cpp',
                                     'engine/src/physics/PhysicsStateBuildFacts.cpp')]
    physics_recipes = [recipe for target in PHYSICS_TARGETS for recipe in recipes[target]]
    platform_recipes = recipes['HoroPhysics'] + recipes['HoroPhysicsAuthoring'] + recipes['HoroPhysicsCollision']
    solver_facts, physics_facts, platform_facts = effective_facts(profile, recipes['Jolt'], physics_recipes, platform_recipes)
    manifest = {
        'version': 1,
        'solver': {'facts': solver_facts, 'files': solver_files, 'recipes': recipes['Jolt']},
        'physics': {'facts': physics_facts, 'files': physics_files,
                    'recipes': physics_recipes},
        'platform': {'facts': platform_facts, 'files': platform_files, 'recipes': platform_recipes},
    }
    return manifest, memberships


def depfile_content(target, manifest, memberships):
    def escape(path):
        value = Path(path).as_posix()
        require('\r' not in value and '\n' not in value, 'Invalid newline in Physics input path')
        return value.replace('$', '$$').replace('#', r'\#').replace(' ', r'\ ')

    dependencies = sorted({item['path'] for section in ('solver', 'physics', 'platform')
                           for item in manifest[section]['files']} | {str(path) for path in memberships})
    return (escape(target) + ': ' + ' '.join(map(escape, dependencies)) + '\n').encode()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument('--profile', type=Path, required=True)
    common.add_argument('--recipes', type=Path, required=True)
    commands = parser.add_subparsers(dest='operation', required=True)
    select = commands.add_parser('select', parents=[common], help='Select candidate recipes from the configured build')
    select.add_argument('--compile-commands', type=Path, required=True)
    collect_inputs = commands.add_parser('collect', parents=[common], help='Validate recipes and identify compatibility inputs')
    collect_inputs.add_argument('--manifest', type=Path, required=True)
    collect_inputs.add_argument('--depfile', type=Path, required=True)
    collect_inputs.add_argument('--depfile-target', type=Path, required=True)
    collect_inputs.add_argument('--windows-argv-exporter', type=Path)
    args = parser.parse_args()
    profile = read_bounded(args.profile, 1024 * 1024)
    build = Path(profile['buildRoot']).resolve(strict=True)
    recipe_path = args.recipes.resolve()
    require(recipe_path.parent == args.profile.resolve().parent and recipe_path.is_relative_to(build),
            'Selected recipes must be stored beside the configured profile')
    if args.operation == 'select':
        require(args.compile_commands.resolve(strict=True) == build / 'compile_commands.json',
                'Compilation database is not from the configured build')
        database = read_bounded(args.compile_commands, 128 * 1024 * 1024)
        atomic_write(recipe_path, canonical(select_recipes(database)) + b'\n')
        return

    recipes = read_bounded(recipe_path, 128 * 1024 * 1024)
    manifest, memberships = collect(profile, recipes, args.windows_argv_exporter)
    atomic_write(args.manifest, canonical(manifest) + b'\n')
    atomic_write(args.depfile, depfile_content(args.depfile_target, manifest, memberships))


if __name__ == '__main__':
    main()
