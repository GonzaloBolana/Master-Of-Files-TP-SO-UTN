#include "storage.h"

// Variables internas del FS
static char path_files[PATH_MAX];
static char path_physical[PATH_MAX];
static char path_bitmap[PATH_MAX];
static char path_superbloque[PATH_MAX];

t_config* blocks_hash_config = NULL;
char* path_hash_index = NULL;

int block_size = 0;
int blocks_count = 0; 

char* obtener_nombre_bloque(int numero) {
    return string_from_format("block%04d", numero);
}
char* calcular_md5_bloque(void* datos, int size) {
    return crypto_md5(datos, size); 
}
// Helper para crear carpetas recursivas (ej: /a/b/c)
void mkdir_recursive(const char *path) {
    char tmp[PATH_MAX];
    char *p = NULL;
    size_t len;
    snprintf(tmp, sizeof(tmp), "%s", path);
    len = strlen(tmp);
    if (tmp[len - 1] == '/') tmp[len - 1] = 0;
    for (p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0; mkdir(tmp, 0777); *p = '/';
        }
    }
    mkdir(tmp, 0777);
}

// 1. INICIALIZACIÓN
void storage_fs_init(char* punto_montaje_cfg, t_log* logger) {

    snprintf(path_files, PATH_MAX, "%s/files", punto_montaje_cfg);
    snprintf(path_physical, PATH_MAX, "%s/physical_blocks", punto_montaje_cfg);
    snprintf(path_bitmap, PATH_MAX, "%s/bitmap.bin", punto_montaje_cfg);
    snprintf(path_superbloque, PATH_MAX, "%s/superblock.config", punto_montaje_cfg);

    // Creamos las carpetas
    mkdir_recursive(punto_montaje_cfg);
    mkdir_recursive(path_files);
    mkdir_recursive(path_physical);
    
    // SI ES FRESH START (limpiamos todo)
    int fresh = config_get_int_value(config_storage, "FRESH_START");

    // --- LOGICA DE SUPERBLOQUE ---
    FILE* f_super = fopen(path_superbloque, "r");
    
    if (!f_super || fresh) {
        // CASO 1: No existe o es Fresh Start -> Creamos de cero
        if (f_super) fclose(f_super); 
        
        //Definimos valores por defecto en las GLOBALES
        blocks_count = 1024; 
        block_size = 128; // Valor por defecto si no existe archivo
        
        int fs_size = blocks_count * block_size;

        f_super = fopen(path_superbloque, "w");
        if (f_super) {
            fprintf(f_super, "BLOCK_SIZE=%d\nFS_SIZE=%d\n", block_size, fs_size);
            fclose(f_super);
            log_info(logger, "Superbloque creado: %d bloques (Size: %d).", blocks_count, block_size);
        }
    } else {
        // Si Ya existe -> Leemos del archivo
        fclose(f_super);
        
        t_config* super_cfg = config_create(path_superbloque);
        int fs_size = config_get_int_value(super_cfg, "FS_SIZE");
        
        //Cargamos la global desde el archivo
        block_size = config_get_int_value(super_cfg, "BLOCK_SIZE");
        
        // Recuperamos blocks_count
        blocks_count = fs_size / block_size;
        
        config_destroy(super_cfg);
        log_info(logger, "Superbloque cargado: %d bloques (Size: %d).", blocks_count, block_size);
    }

    // LEVANTAMOS BITMAP
    int fd = open(path_bitmap, O_RDWR | O_CREAT, 0666);
    if (fd == -1) { log_error(logger, "Error abriendo bitmap"); exit(1); }
    
    size_t size_bytes = blocks_count / 8;
    if (blocks_count % 8 != 0) size_bytes++; // Ajuste

    ftruncate(fd, size_bytes);
    
    void* map = mmap(NULL, size_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    g_bitmap = bitarray_create_with_mode((char*)map, size_bytes, LSB_FIRST);

    if (fresh) {
        for(int i=0; i<bitarray_get_max_bit(g_bitmap); i++) bitarray_clean_bit(g_bitmap, i);
        msync(g_bitmap->bitarray, g_bitmap->size, MS_SYNC);
    }

    // CREAMOS EL BLOQUE 0
    char p0[PATH_MAX]; snprintf(p0, PATH_MAX, "%s/block0000.dat", path_physical);
    
    if (access(p0, F_OK) == -1 || fresh) {
        FILE* f = fopen(p0, "wb");
        void* ceros = calloc(1, block_size);
        fwrite(ceros, 1, block_size, f);
        free(ceros); fclose(f);
        log_info(logger, "Bloque 0 creado.");
    }
    bitarray_set_bit(g_bitmap, 0); 

    // --- INICIALIZAR HASH INDEX ---
    path_hash_index = string_from_format("%s/blocks_hash_index.config", punto_montaje_cfg);
    if (access(path_hash_index, F_OK) == -1) {
        FILE* f = fopen(path_hash_index, "w");
        fclose(f);
    }
    // Lo levantamos como t_config
    blocks_hash_config = config_create(path_hash_index);
    log_info(logger, "Índice de Hashes cargado.");

    log_info(logger, "FS Inicializado Correctamente.");
}

// Helper para retardos
void aplicar_retardo_operacion() {
    int t = config_get_int_value(config_storage, "RETARDO_OPERACION");
    if (t > 0) usleep(t * 1000);
}
void aplicar_retardo_acceso_bloque() {
    int t = config_get_int_value(config_storage, "RETARDO_ACCESO_BLOQUE");
    if (t > 0) usleep(t * 1000);
}

// 2. CREACION DE ARCHIVO
int crear_file_tag(const char* nombre_file, const char* tag) {
    aplicar_retardo_operacion();
    char path[PATH_MAX];
    snprintf(path, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);

    if (access(path, F_OK) == 0) {
        log_error(logger_storage, "Error: El archivo %s:%s ya existe", nombre_file, tag);
        return -1;
    }

    mkdir_recursive(path); // Crea la carpeta del Tag
    
    char meta[PATH_MAX]; snprintf(meta, PATH_MAX, "%s/metadata.config", path);
    FILE* f = fopen(meta, "w");
    if (f) {
        fprintf(f, "TAMAÑO=0\nESTADO=WORK_IN_PROGRESS\nBLOCKS=[]\n");
        fclose(f);
    }
    
    char logic[PATH_MAX]; snprintf(logic, PATH_MAX, "%s/logical_blocks", path);
    mkdir_recursive(logic); // Crea carpeta logical_blocks
    
    log_info(logger_storage, "## - File Creado %s:%s", nombre_file, tag);
    return 0;
}

// 3. TRUNCAR (Agrandar o achicar)
int truncar_file_tag(const char* nombre_file, const char* tag, size_t new_size, int q_id) {
    aplicar_retardo_operacion();
    char path_base[PATH_MAX];
    snprintf(path_base, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);
    
    char meta[PATH_MAX]; snprintf(meta, PATH_MAX, "%s/metadata.config", path_base);
    if(access(meta, F_OK) == -1) {
        log_error(logger_storage, "##%d - Tag no existe %s:%s", q_id, nombre_file, tag);
        return -1; 
    }

    t_config* cfg = config_create(meta);
    int act = config_get_int_value(cfg, "TAMAÑO");
    int b_act = (act + block_size - 1) / block_size;
    int b_new = (new_size + block_size - 1) / block_size;

    char log_dir[PATH_MAX]; snprintf(log_dir, PATH_MAX, "%s/logical_blocks", path_base);
    char phys0[PATH_MAX]; snprintf(phys0, PATH_MAX, "%s/block0000.dat", path_physical);

    //LOGICA DE HARDLINKS---
    if (b_new > b_act) {
        for(int i=b_act; i<b_new; i++) {
            char p_link[PATH_MAX]; snprintf(p_link, PATH_MAX, "%s/%d.dat", log_dir, i);
            link(phys0, p_link);

            log_info(logger_storage, "##%d - %s:%s Se agregó el hard link del bloque lógico %d al bloque físico 0", 
                     q_id, nombre_file, tag, i);
        }
    }
    else if (b_new < b_act) {
        for(int i=b_act-1; i>=b_new; i--) {
            char p_link[PATH_MAX]; snprintf(p_link, PATH_MAX, "%s/%d.dat", log_dir, i);
            unlink(p_link);
            log_info(logger_storage, "##%d - %s:%s Se eliminó el hard link del bloque lógico %d al bloque físico", 
                     q_id, nombre_file, tag, i);
        }
    }

    // --- 2. ACTUALIZAR METADATA "BLOCKS=[...]" (NUEVO) ---
    
    // Obtenemos la lista actual (array de strings)
    char** bloques_str = config_get_array_value(cfg, "BLOCKS");
    int len_old = 0;
    while(bloques_str && bloques_str[len_old]) len_old++;

    // Armamos la nueva string
    char* nueva_lista = string_new();
    string_append(&nueva_lista, "[");

    for (int i = 0; i < b_new; i++) {
        if (i > 0) string_append(&nueva_lista, ",");
        
        if (i < len_old) {
            // Mantener valor viejo (ej: "5")
            string_append(&nueva_lista, bloques_str[i]);
        } else {
            // Bloque nuevo -> Apunta a 0 por defecto
            string_append(&nueva_lista, "0");
        }
    }
    string_append(&nueva_lista, "]");

    // Guardamos
    config_set_value(cfg, "TAMAÑO", string_itoa(new_size));
    config_set_value(cfg, "BLOCKS", nueva_lista);
    config_save(cfg);
    
    // Limpieza
    config_destroy(cfg);
    free(nueva_lista);

    log_info(logger_storage, "##%d - File Truncado %s:%s - Tam: %ld", q_id, nombre_file, tag, new_size);
    return 0;
}

// 4. ESCRIBIR BLOQUE 
int escribir_bloque_logico(char* nombre_file, char* tag, int nro_pag, void* datos) {
    aplicar_retardo_acceso_bloque();

    //VALIDACIÓN DE COMMIT
    char path_meta_check[PATH_MAX]; 
    snprintf(path_meta_check, PATH_MAX, "%s/%s/%s/metadata.config", path_files, nombre_file, tag);
    
    t_config* cfg_check = config_create(path_meta_check);
    
    // Si no existe el config, algo raro pasa (archivo no existe), devolvemos error
    if (!cfg_check) {
        log_error(logger_storage, "Error WRITE: No existe metadata para %s:%s", nombre_file, tag);
        return -1;
    }

    char* estado = config_get_string_value(cfg_check, "ESTADO");
    // Si dice COMMITED, prohibimos escribir
    if (estado && strcmp(estado, "COMMITED") == 0) {
        log_error(logger_storage, "Error WRITE: El archivo %s:%s está COMMITED y no se puede modificar", nombre_file, tag);
        config_destroy(cfg_check);
        return -1;
    }
    config_destroy(cfg_check);

    // 1. Reservar Físico
    int libre = -1;
    pthread_mutex_lock(&mutex_bitmap);
    for(int i=0; i<blocks_count; i++) {
        if(!bitarray_test_bit(g_bitmap, i)) {
            bitarray_set_bit(g_bitmap, i);
            libre = i;
            break;
        }
    }
    pthread_mutex_unlock(&mutex_bitmap);
    
    if(libre == -1) {
        log_error(logger_storage, "SIN ESPACIO EN DISCO");
        return -1;
    }
    log_info(logger_storage, "## - Bloque Físico Reservado - Número de Bloque: %d", libre);

    // 2. Escribir DATOS
    char p_phys[PATH_MAX]; snprintf(p_phys, PATH_MAX, "%s/block%04d.dat", path_physical, libre);
    FILE* f = fopen(p_phys, "wb");
    fwrite(datos, 1, block_size, f);
    fclose(f);

    // 3. Actualizar HARDLINK
    char p_log[PATH_MAX]; snprintf(p_log, PATH_MAX, "%s/%s/%s/logical_blocks/%d.dat", 
                                  path_files, nombre_file, tag, nro_pag);
    unlink(p_log);
    link(p_phys, p_log);
    
    // --- 4. ACTUALIZAR METADATA "BLOCKS=[...]" (NUEVO) ---
    char path_meta[PATH_MAX]; 
    snprintf(path_meta, PATH_MAX, "%s/%s/%s/metadata.config", path_files, nombre_file, tag);
    
    t_config* cfg = config_create(path_meta);
    if (cfg) {
        char** bloques_str = config_get_array_value(cfg, "BLOCKS");
        int len = 0; while(bloques_str && bloques_str[len]) len++;

        // Reconstruir lista reemplazando el índice nro_pag
        char* nueva_lista = string_new();
        string_append(&nueva_lista, "[");
        
        for (int i = 0; i < len; i++) {
            if (i > 0) string_append(&nueva_lista, ",");
            
            if (i == nro_pag) {
                // ACÁ ESTÁ LA MAGIA: Ponemos el nuevo ID físico
                char* num = string_itoa(libre);
                string_append(&nueva_lista, num);
                free(num);
            } else {
                // Mantenemos el anterior
                string_append(&nueva_lista, bloques_str[i]);
            }
        }
        string_append(&nueva_lista, "]");
        
        config_set_value(cfg, "BLOCKS", nueva_lista);
        config_save(cfg);
        config_destroy(cfg);
        free(nueva_lista);
    }
    
    log_info(logger_storage, "## - Bloque Lógico Escrito %s:%s - Número de Bloque: %d", 
             nombre_file, tag, nro_pag);

    return 0;
}

// 5. LEER BLOQUE
void* leer_bloque_logico(char* nombre_file, char* tag, int nro_pag) {
    aplicar_retardo_acceso_bloque();

    char path_meta[PATH_MAX]; 
    snprintf(path_meta, PATH_MAX, "%s/%s/%s/metadata.config", path_files, nombre_file, tag);

    t_config* cfg = config_create(path_meta);
    if (cfg) {
        int tam = config_get_int_value(cfg, "TAMAÑO");
        int max_bloques = (tam + block_size - 1) / block_size;
        config_destroy(cfg);

        if (nro_pag >= max_bloques) {
            log_error(logger_storage, "Error READ: Pagina %d fuera de limite (Max %d)", nro_pag, max_bloques);
            return NULL; // Devolvemos NULL para indicar error
        }
    } else {
        return NULL; // No existe archivo
    }

    void* buf = calloc(1, block_size);
    char p[PATH_MAX]; 
    snprintf(p, PATH_MAX, "%s/%s/%s/logical_blocks/%d.dat", path_files, nombre_file, tag, nro_pag);
    
    FILE* f = fopen(p, "rb");
    if(f) {
        fread(buf, 1, block_size, f);
        fclose(f);
    }
    log_info(logger_storage, "## - Bloque Lógico Leído %s:%s - Número de Bloque: %d", nombre_file, tag, nro_pag);
    return buf;
}

int crear_tag(char* f_orig, char* t_orig, char* t_dest) {
    aplicar_retardo_operacion();
    
    char path_src[PATH_MAX];
    snprintf(path_src, PATH_MAX, "%s/%s/%s", path_files, f_orig, t_orig);
    
    char path_dst[PATH_MAX];
    snprintf(path_dst, PATH_MAX, "%s/%s/%s", path_files, f_orig, t_dest);
    
    if (access(path_dst, F_OK) == 0) {
        log_error(logger_storage, "Error TAG: Destino %s:%s ya existe", f_orig, t_dest);
        return -1;
    }

    // Verificar origen
    if (access(path_src, F_OK) == -1) {
        log_error(logger_storage, "Error TAG: Origen no existe");
        return -1;
    }
    
    // Crear estructura destino
    mkdir_recursive(path_dst);
    char path_log_dst[PATH_MAX]; snprintf(path_log_dst, PATH_MAX, "%s/logical_blocks", path_dst);
    mkdir_recursive(path_log_dst);

    // 1. COPIAR METADATA (Copiamos el archivo texto plano)
    char meta_src[PATH_MAX]; snprintf(meta_src, PATH_MAX, "%s/metadata.config", path_src);
    char meta_dst[PATH_MAX]; snprintf(meta_dst, PATH_MAX, "%s/metadata.config", path_dst);
    
    FILE* fsrc = fopen(meta_src, "r");
    FILE* fdst = fopen(meta_dst, "w");
    if (fsrc && fdst) {
        char buffer[1024];
        while (fgets(buffer, sizeof(buffer), fsrc)) {
            // Forzamos el estado a WORK_IN_PROGRESS en el destino
            if (strncmp(buffer, "ESTADO=", 7) == 0) {
                fprintf(fdst, "ESTADO=WORK_IN_PROGRESS\n");
            } else {
                fputs(buffer, fdst);
            }
        }
        fclose(fsrc);
        fclose(fdst);
    }

    // 2. COPIAR BLOQUES LÓGICOS (Crear nuevos Hard Links)
    // Iteramos sobre los bloques del origen y creamos links en el destino
    char path_log_src[PATH_MAX]; snprintf(path_log_src, PATH_MAX, "%s/logical_blocks", path_src);
    
    DIR* d = opendir(path_log_src);
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_type == DT_REG) {
                char src_file[PATH_MAX]; snprintf(src_file, PATH_MAX, "%s/%s", path_log_src, ent->d_name);
                char dst_file[PATH_MAX]; snprintf(dst_file, PATH_MAX, "%s/%s", path_log_dst, ent->d_name);
                
                // Linkeamos: El archivo nuevo apuntará al MISMO bloque físico
                link(src_file, dst_file);
            }
        }
        closedir(d);
    }

    log_info(logger_storage, "## - Tag creado %s:%s", f_orig, t_dest);
}

void eliminar_tag(char* nombre_file, char* tag) {
    aplicar_retardo_operacion();
    char path_tag[PATH_MAX];
    snprintf(path_tag, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);
    
    if (access(path_tag, F_OK) == -1) return; // Ya no existe

    // 1. Borrar contenido de logical_blocks
    char path_logical[PATH_MAX];
    snprintf(path_logical, PATH_MAX, "%s/logical_blocks", path_tag);
    
    DIR* d = opendir(path_logical);
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_type == DT_REG) { // Si es archivo regular
                char file_path[PATH_MAX];
                snprintf(file_path, PATH_MAX, "%s/%s", path_logical, ent->d_name);
                unlink(file_path); // Borrar hardlink
                // Nota: Acá iría la lógica de liberar bit si nlink == 0
            }
        }
        closedir(d);
    }
    rmdir(path_logical); // Borrar carpeta vacía

    // 2. Borrar metadata
    char path_meta[PATH_MAX];
    snprintf(path_meta, PATH_MAX, "%s/metadata.config", path_tag);
    unlink(path_meta);

    // 3. Borrar carpeta del tag
    rmdir(path_tag);

    log_info(logger_storage, "## - Tag Eliminado %s:%s", nombre_file, tag);
}
int marcar_commit(char* nombre_file, char* tag) {
    aplicar_retardo_operacion();
    char path_tag[PATH_MAX];
    snprintf(path_tag, PATH_MAX, "%s/%s/%s", path_files, nombre_file, tag);
    char path_meta[PATH_MAX]; snprintf(path_meta, PATH_MAX, "%s/metadata.config", path_tag);

    if (access(path_meta, F_OK) == -1) {
        log_error(logger_storage, "Commit: No existe %s:%s", nombre_file, tag);
        return -1;
    }

    // 1. Recorremos los bloques lógicos
    char path_logical[PATH_MAX]; 
    snprintf(path_logical, PATH_MAX, "%s/logical_blocks", path_tag);

    DIR* d = opendir(path_logical);
    if (d) {
        struct dirent* ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_type == DT_REG) {
                // Armamos path del bloque lógico (hardlink)
                char p_log[PATH_MAX]; 
                snprintf(p_log, PATH_MAX, "%s/%s", path_logical, ent->d_name);
                
                // Leemos el contenido del bloque físico al que apunta
                FILE* f = fopen(p_log, "rb");
                if (!f) continue;
                
                void* buffer = malloc(block_size);
                fread(buffer, 1, block_size, f);
                fclose(f);

                // CALCULAMOS HASH MD5
                char* hash = calcular_md5_bloque(buffer, block_size); // Función de commons
                free(buffer);

                // VERIFICAMOS SI YA EXISTE EN EL ÍNDICE
                if (config_has_property(blocks_hash_config, hash)) {
                    // --- DEDUPLICACIÓN ---
                    char* block_existente_nombre = config_get_string_value(blocks_hash_config, hash);
                    // Ej: "block0003"

                    // Construimos path del físico existente
                    char p_fisico_viejo[PATH_MAX];
                    snprintf(p_fisico_viejo, PATH_MAX, "%s/%s.dat", path_physical, block_existente_nombre);

                    // Obtenemos info del bloque actual para liberarlo después
                    struct stat st;
                    stat(p_log, &st); // Obtenemos inode para saber qué bloque físico era

                    // Si ya apuntaba al mismo, no hacemos nada. Si no:
                    // 1. Borramos el link lógico actual
                    unlink(p_log);

                    // 2. Creamos link al bloque físico VIEJO (el que ya tenía el hash)
                    link(p_fisico_viejo, p_log);

                    log_info(logger_storage, "## - Deduplicación: %s:%s Bloque Lógico %s se reasigna a %s", 
                             nombre_file, tag, ent->d_name, block_existente_nombre);
                } 
                else {
                    // Buscar por inodo en physical_blocks
                    struct stat st_log;
                    stat(p_log, &st_log);
                    
                    // Buscamos cuál blockXXXX.dat tiene el mismo inodo
                    char nombre_fisico[50] = "DESCONOCIDO";
                    for(int i=0; i<blocks_count; i++) {
                        char p_phys_temp[PATH_MAX];
                        snprintf(p_phys_temp, PATH_MAX, "%s/block%04d.dat", path_physical, i);
                        struct stat st_phys;
                        if(stat(p_phys_temp, &st_phys) == 0) {
                            if (st_phys.st_ino == st_log.st_ino) {
                                sprintf(nombre_fisico, "block%04d", i);
                                break;
                            }
                        }
                    }
                    
                    // Guardamos en config
                    config_set_value(blocks_hash_config, hash, nombre_fisico);
                }
                free(hash);
            }
        }
        closedir(d);
    }
    else {
        log_error(logger_storage, "Commit: Error abriendo carpeta logical_blocks");
        return -1; 
    }

    // Guardamos cambios en el archivo de hashes
    if (blocks_hash_config) config_save(blocks_hash_config);

    // Actualizamos Metadata a COMMITED
    t_config* cfg = config_create(path_meta);
    if (cfg) {
        config_set_value(cfg, "ESTADO", "COMMITED");
        config_save(cfg);
        config_destroy(cfg);
    } else {
        log_error(logger_storage, "Commit: No se pudo actualizar metadata");
        return -1; 
    }
    
    log_info(logger_storage, "## - Commit de File:Tag %s:%s", nombre_file, tag);
    return 0;
}